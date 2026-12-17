#include "svc/weather.h"

#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <mutex>

#include "core/json.h"
#include "core/l10n.h"
#include "hal/hal.h"
#include "hal/net.h"
#include "svc/battery.h"
#include "svc/clock.h"
#include "svc/network.h"
#include "svc/settings.h"
#include "sys/runtime.h"

namespace svc::weather {

namespace {

namespace key = settings::key;
using core::Json;

constexpr uint32_t kMinuteMs = 60'000;
constexpr uint32_t kRefreshMs = 30 * kMinuteMs;
constexpr uint32_t kLowPowerRefreshMs = 120 * kMinuteMs;
constexpr uint32_t kRetryMs[] = {2 * kMinuteMs, 5 * kMinuteMs, 15 * kMinuteMs};
constexpr uint32_t kStaleMs = 180 * kMinuteMs;

constexpr const char* kIpUrl = "https://uapis.cn/api/v1/network/myip";
constexpr const char* kIpFallbackUrl = "https://ipapi.co/json/";
// AMap search, with the user's Web service key: addresses, estates and districts
// across China, from pinyin or Chinese. Coordinates come in GCJ-02, a few hundred meters off WGS-84: well
// inside a forecast cell.
constexpr const char* kAmapTipsUrl = "https://restapi.amap.com/v3/assistant/inputtips?key=";
// unixtime spares parsing local ISO strings; forecast_hours makes hourly start at
// the current hour.
constexpr const char* kForecastUrl =
    "https://api.open-meteo.com/v1/forecast?timezone=auto&timeformat=unixtime&forecast_days=7"
    "&forecast_hours=24&wind_speed_unit=ms"
    "&current=temperature_2m,apparent_temperature,relative_humidity_2m,weather_code,is_day,"
    "wind_speed_10m,wind_direction_10m,uv_index"
    "&hourly=temperature_2m,weather_code,precipitation_probability,is_day"
    "&daily=weather_code,temperature_2m_max,temperature_2m_min,sunrise,sunset,uv_index_max,"
    "precipitation_probability_max";
constexpr const char* kAirUrl =
    "https://air-quality-api.open-meteo.com/v1/air-quality?current=us_aqi,pm2_5";
constexpr const char* kSearchUrl =
    "https://geocoding-api.open-meteo.com/v1/search?count=8&format=json";

struct Fetched {
    bool ok = false;
    Place place;
    Forecast forecast;
    Air air;
};

std::mutex mutex;
std::atomic<uint32_t> versionCounter{0};
Snapshot data;  // guarded by mutex
// UI thread only.
Place ipPlace;            // where the current connection is, once located
bool located = false;
bool loading = false;
uint32_t generation = 0;  // bumped when the place to fetch changes
uint32_t searchSerial = 0;
size_t failures = 0;      // consecutive failed refreshes
sys::TimerId refreshTimer = 0;
sys::TimerId staleTimer = 0;
uint32_t attemptedAtMs = 0;  // when the last refresh started, whatever came of it

void changed() {
    ++versionCounter;
    hal::wakeUi();
}

bool get(const std::string& url, std::string& body) {
    hal::http::Request request;
    request.url = url;
    hal::http::Response response = hal::http::perform(request);
    body = std::move(response.body);
    return response.ok();
}

std::string urlEncode(const std::string& text) {
    std::string out;
    for (unsigned char c : text) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            out += static_cast<char>(c);
        } else {
            char escaped[4];
            std::snprintf(escaped, sizeof(escaped), "%%%02X", c);
            out += escaped;
        }
    }
    return out;
}

// AMap's "longitude,latitude".
bool parseLongLat(const std::string& text, double& latitude, double& longitude) {
    char* end = nullptr;
    longitude = std::strtod(text.c_str(), &end);
    if (end == text.c_str() || *end != ',') return false;
    const char* start = end + 1;
    latitude = std::strtod(start, &end);
    return end != start && *end == '\0' && std::fabs(latitude) <= 90 && std::fabs(longitude) <= 180;
}

// Reads required numbers: one missing or mistyped value fails the whole parse.
struct Reader {
    bool ok = true;
    double number(const Json& value) {
        if (!value.isNumber()) ok = false;
        return value.asDouble();
    }
    float real(const Json& value) { return static_cast<float>(number(value)); }
    int integer(const Json& value) { return static_cast<int>(std::lround(number(value))); }
};

Fetched fetch(Place place, bool locate) {
    Fetched fetched;
    std::string body;
    if (locate && !(get(kIpUrl, body) && parseIpLocation(body, place)) &&
        !(get(kIpFallbackUrl, body) && parseIpLocation(body, place))) {
        return fetched;
    }
    fetched.place = place;
    char where[64];
    std::snprintf(where, sizeof(where), "&latitude=%.4f&longitude=%.4f", place.latitude, place.longitude);
    if (!get(std::string(kForecastUrl) + where, body) || !parseForecast(body, fetched.forecast)) {
        return fetched;
    }
    if (get(std::string(kAirUrl) + where, body)) parseAir(body, fetched.air);
    fetched.ok = true;
    return fetched;
}

// Due every half hour. In Low Power Mode only every fourth one fetches, so
// turning the mode on or off takes effect within the half hour.
void refreshDue() {
    if (battery::lowPowerMode() && hal::millis() - attemptedAtMs < kLowPowerRefreshMs) {
        refreshTimer = sys::after(kRefreshMs, refreshDue);
        return;
    }
    refresh();
}

void finish(uint32_t fetchedGeneration, bool automatic, const Fetched& fetched) {
    loading = false;
    if (fetchedGeneration != generation) {
        // The place changed while this was in flight: the answer is for the old one.
        {
            std::lock_guard lock(mutex);
            data.state = State::Idle;
        }
        refresh();
        return;
    }
    {
        std::lock_guard lock(mutex);
        data.state = fetched.ok ? State::Ready : State::Failed;
        if (fetched.ok) {
            data.hasData = true;
            data.stale = false;
            data.place = fetched.place.name;
            data.placeByIp = automatic;
            data.forecast = fetched.forecast;
            data.air = fetched.air;
            data.updatedAt = clock::now();
        }
    }
    uint32_t delay = kRefreshMs;
    void (*next)() = refreshDue;
    if (fetched.ok) {
        failures = 0;
        if (automatic) {
            ipPlace = fetched.place;
            located = true;
        }
        sys::cancel(staleTimer);
        staleTimer = sys::after(kStaleMs, [] {
            {
                std::lock_guard lock(mutex);
                data.stale = true;
            }
            changed();
        });
    } else if (++failures <= std::size(kRetryMs)) {
        delay = kRetryMs[failures - 1];
        next = refresh;
    }
    changed();
    refreshTimer = sys::after(delay, next);
}

void setAutomatic(bool automatic) {
    settings::setBool(key::kWeatherAuto, automatic);
    {
        std::lock_guard lock(mutex);
        data.automatic = automatic;
    }
    ++generation;
    failures = 0;
    changed();
    refresh();
}

}  // namespace

void begin() {
    sys::cancel(refreshTimer);
    sys::cancel(staleTimer);
    refreshTimer = staleTimer = 0;
    located = loading = false;
    failures = 0;
    ++generation;
    {
        std::lock_guard lock(mutex);
        data = {};
        data.automatic = settings::getBool(key::kWeatherAuto);
    }
    network::onConnected([] {
        // A new connection may be a new place.
        located = false;
        failures = 0;
        ++generation;
        refresh();
    });
    refresh();
}

Snapshot snapshot() {
    std::lock_guard lock(mutex);
    Snapshot copy = data;
    if (copy.hasData && copy.place.empty()) copy.place = L("我的位置", "My Location");
    return copy;
}

uint32_t version() { return versionCounter; }

void refresh() {
    sys::cancel(refreshTimer);
    refreshTimer = 0;
    // Offline, the next refresh comes from the connect observer.
    if (loading || !network::connected()) return;
    Place place = ipPlace;
    bool automatic = settings::getBool(key::kWeatherAuto);
    if (!automatic) {
        place.name = settings::getString(key::kWeatherCity);
        place.latitude = std::strtod(settings::getString(key::kWeatherLat).c_str(), nullptr);
        place.longitude = std::strtod(settings::getString(key::kWeatherLon).c_str(), nullptr);
    }
    bool locate = automatic && !located;
    loading = true;
    attemptedAtMs = hal::millis();
    {
        std::lock_guard lock(mutex);
        data.state = State::Loading;
    }
    changed();
    auto fetched = std::make_shared<Fetched>();
    sys::transfer([=] { *fetched = fetch(place, locate); },
                  [=, started = generation] { finish(started, automatic, *fetched); });
}

void search(const std::string& query, SearchCallback callback) {
    uint32_t serial = ++searchSerial;
    auto places = std::make_shared<std::vector<Place>>();
    auto ok = std::make_shared<bool>(false);
    sys::transfer([=] { *ok = findPlaces(query, *places); },
                  [=] {
                      if (serial == searchSerial) callback(*ok, *places);
                  });
}

bool findPlaces(const std::string& query, std::vector<Place>& out) {
    std::string amapKey = settings::getString(key::kAmapKey);
    bool amap = !amapKey.empty();
    std::string url = amap ? kAmapTipsUrl + urlEncode(amapKey) + "&keywords=" + urlEncode(query)
                           : std::string(kSearchUrl) + "&language=" +
                                 (core::language() == core::Language::Chinese ? "zh" : "en") +
                                 "&name=" + urlEncode(query);
    std::string body;
    return get(url, body) && (amap ? parseAmapTips(body, out) : parsePlaces(body, out));
}

const char* searchHint() {
    if (settings::getString(key::kAmapKey).empty()) return L("拼音或英文名称", "City name");
    return L("拼音搜地址、小区或城市", "Pinyin for an address in China");
}

const char* searchFailureHint() {
    if (settings::getString(key::kAmapKey).empty()) return L("请检查网络连接", "Check connection");
    return L("请检查网络连接和高德 Key", "Check connection and AMap key");
}

void choose(const Place& place) {
    char number[24];
    settings::setString(key::kWeatherCity, place.name);
    std::snprintf(number, sizeof(number), "%.4f", place.latitude);
    settings::setString(key::kWeatherLat, number);
    std::snprintf(number, sizeof(number), "%.4f", place.longitude);
    settings::setString(key::kWeatherLon, number);
    setAutomatic(false);
}

void useAutomatic() { setAutomatic(true); }

bool isDaylightNow() {
    int64_t now = clock::now();
    std::lock_guard lock(mutex);
    if (!data.hasData) return true;
    for (const Day& day : data.forecast.days) {
        if (now >= day.date && now < day.date + 86400) return now >= day.sunrise && now < day.sunset;
    }
    // The clock is outside the forecast (not set yet, or the data is days old).
    return data.forecast.current.isDay;
}

bool parseForecast(std::string_view body, Forecast& out) {
    bool valid = false;
    Json root = Json::parse(body, &valid);
    const Json& current = root["current"];
    const Json& hourly = root["hourly"];
    const Json& daily = root["daily"];
    if (!valid) return false;

    Reader r;
    Forecast f;
    f.utcOffsetSeconds = r.integer(root["utc_offset_seconds"]);
    Current& c = f.current;
    c.temperatureC = r.real(current["temperature_2m"]);
    c.apparentC = r.real(current["apparent_temperature"]);
    c.humidityPercent = r.integer(current["relative_humidity_2m"]);
    c.condition = conditionFromWmo(r.integer(current["weather_code"]));
    c.isDay = r.integer(current["is_day"]) != 0;
    c.windSpeedMs = r.real(current["wind_speed_10m"]);
    c.windBeaufort = beaufort(c.windSpeedMs);
    c.windDirectionDeg = r.integer(current["wind_direction_10m"]);
    // Open-Meteo answers null where a model has no value; for these optional
    // figures that reads as 0. The current UV index falls back to today's maximum.
    const Json& uv = current["uv_index"].isNumber() ? current["uv_index"] : daily["uv_index_max"][0];
    c.uvIndex = static_cast<float>(uv.asDouble());
    for (size_t i = 0; i < kHours; ++i) {
        Hour& h = f.hours[i];
        h.time = static_cast<int64_t>(r.number(hourly["time"][i]));
        h.temperatureC = r.real(hourly["temperature_2m"][i]);
        h.condition = conditionFromWmo(r.integer(hourly["weather_code"][i]));
        h.precipitationPercent = static_cast<int>(hourly["precipitation_probability"][i].asInt());
        h.isDay = r.integer(hourly["is_day"][i]) != 0;
    }
    for (size_t i = 0; i < kDays; ++i) {
        Day& d = f.days[i];
        d.date = static_cast<int64_t>(r.number(daily["time"][i]));
        d.condition = conditionFromWmo(r.integer(daily["weather_code"][i]));
        d.maxC = r.real(daily["temperature_2m_max"][i]);
        d.minC = r.real(daily["temperature_2m_min"][i]);
        d.sunrise = static_cast<int64_t>(r.number(daily["sunrise"][i]));
        d.sunset = static_cast<int64_t>(r.number(daily["sunset"][i]));
        d.uvIndexMax = static_cast<float>(daily["uv_index_max"][i].asDouble());
        d.precipitationPercent = static_cast<int>(daily["precipitation_probability_max"][i].asInt());
    }
    if (!r.ok) return false;
    out = f;
    return true;
}

bool parseAir(std::string_view body, Air& out) {
    bool valid = false;
    Json root = Json::parse(body, &valid);
    Reader r;
    Air air;
    air.usAqi = r.integer(root["current"]["us_aqi"]);
    air.pm25 = r.real(root["current"]["pm2_5"]);
    air.valid = true;
    if (!valid || !r.ok) return false;
    out = air;
    return true;
}

bool parsePlaces(std::string_view body, std::vector<Place>& out) {
    bool valid = false;
    Json root = Json::parse(body, &valid);
    if (!valid || !root.isObject()) return false;
    Reader r;
    std::vector<Place> places;
    // No match is an answer without "results", not an error.
    for (const Json& item : root["results"].items()) {
        Place place;
        place.name = item["name"].asString();
        place.admin1 = item["admin1"].asString();
        place.country = item["country"].asString();
        place.latitude = r.number(item["latitude"]);
        place.longitude = r.number(item["longitude"]);
        if (place.name.empty()) return false;
        places.push_back(std::move(place));
    }
    if (!r.ok) return false;
    out = std::move(places);
    return true;
}

bool parseIpLocation(std::string_view body, Place& out) {
    bool valid = false;
    Json root = Json::parse(body, &valid);
    Reader r;
    Place place;
    place.latitude = r.number(root["latitude"]);
    place.longitude = r.number(root["longitude"]);
    if (!valid || !r.ok || std::fabs(place.latitude) > 90 || std::fabs(place.longitude) > 180) {
        return false;
    }
    // ipapi.co names the city; uapis.cn gives "国家 省 市" in `region`.
    place.name = root["city"].asString();
    if (place.name.empty()) {
        const std::string& region = root["region"].asString();
        size_t start = 0;
        for (int skipped = 0; skipped < 2 && region.find(' ', start) != std::string::npos; ++skipped) {
            start = region.find(' ', start) + 1;
        }
        place.name = region.substr(start, region.find(' ', start) - start);
        static constexpr std::string_view kCitySuffix = "市";
        if (place.name.size() > kCitySuffix.size() && place.name.ends_with(kCitySuffix)) {
            place.name.resize(place.name.size() - kCitySuffix.size());
        }
    }
    out = place;
    return true;
}

bool parseAmapTips(std::string_view body, std::vector<Place>& out) {
    bool valid = false;
    Json root = Json::parse(body, &valid);
    if (!valid || root["status"].asString() != "1") return false;
    std::vector<Place> places;
    for (const Json& tip : root["tips"].items()) {
        Place place;
        place.name = tip["name"].asString();
        place.admin1 = tip["district"].asString();  // the whole path: province, city, district
        // Tips without a location (the query echoed back, bus lines) cannot be chosen.
        if (place.name.empty() || !parseLongLat(tip["location"].asString(), place.latitude, place.longitude)) {
            continue;
        }
        places.push_back(std::move(place));
    }
    out = std::move(places);
    return true;
}

Condition conditionFromWmo(int code) {
    switch (code) {
        case 0: case 1: return Condition::Clear;
        case 2: return Condition::PartlyCloudy;
        case 3: return Condition::Cloudy;
        case 45: case 48: return Condition::Fog;
        case 51: case 53: case 55: return Condition::Drizzle;
        case 56: case 57: return Condition::Sleet;  // freezing drizzle
        case 61: case 63: case 80: case 81: return Condition::Rain;
        case 65: case 82: return Condition::HeavyRain;
        case 66: case 67: return Condition::FreezingRain;
        case 71: case 73: case 77: case 85: return Condition::Snow;
        case 75: case 86: return Condition::HeavySnow;
        case 95: return Condition::Thunderstorm;
        case 96: case 99: return Condition::ThunderHail;
        default: return Condition::Unknown;
    }
}

const char* conditionName(Condition condition) {
    switch (condition) {
        case Condition::Clear: return L("晴", "Clear");
        case Condition::PartlyCloudy: return L("多云", "Partly Cloudy");
        case Condition::Cloudy: return L("阴", "Cloudy");
        case Condition::Fog: return L("雾", "Fog");
        case Condition::Drizzle: return L("毛毛雨", "Drizzle");
        case Condition::Rain: return L("雨", "Rain");
        case Condition::HeavyRain: return L("大雨", "Heavy Rain");
        case Condition::FreezingRain: return L("冻雨", "Freezing Rain");
        case Condition::Snow: return L("雪", "Snow");
        case Condition::HeavySnow: return L("大雪", "Heavy Snow");
        case Condition::Sleet: return L("雨夹雪", "Sleet");
        case Condition::Thunderstorm: return L("雷阵雨", "Thunderstorm");
        case Condition::ThunderHail: return L("雷阵雨伴冰雹", "Thunderstorm with Hail");
        case Condition::Unknown: break;
    }
    return L("未知", "Unknown");
}

const char* conditionIconName(Condition condition, bool day) {
    switch (condition) {
        case Condition::Clear: return day ? "sun_max" : "moon";
        case Condition::PartlyCloudy: return day ? "cloud_sun" : "cloud_moon";
        case Condition::Cloudy: return "cloud";
        case Condition::Fog: return "cloud_fog";
        case Condition::Drizzle: return "cloud_drizzle";
        case Condition::Rain: return "cloud_rain";
        case Condition::HeavyRain: return "cloud_heavyrain";
        case Condition::FreezingRain: case Condition::Sleet: return "cloud_sleet";
        case Condition::Snow: return "cloud_snow";
        case Condition::HeavySnow: return "snow";
        case Condition::Thunderstorm: return "cloud_bolt";
        case Condition::ThunderHail: return "cloud_bolt_rain";
        case Condition::Unknown: break;
    }
    return "cloud";
}

int beaufort(float metersPerSecond) {
    // Upper bound of each force, m/s.
    static constexpr float kLimits[] = {0.3f, 1.6f, 3.4f, 5.5f, 8.0f, 10.8f,
                                        13.9f, 17.2f, 20.8f, 24.5f, 28.5f, 32.7f};
    int force = 0;
    while (force < 12 && metersPerSecond >= kLimits[force]) ++force;
    return force;
}

const char* windDirectionName(int degrees) {
    switch (((degrees % 360 + 360) % 360 * 2 + 45) / 90 % 8) {
        case 0: return L("北风", "N");
        case 1: return L("东北风", "NE");
        case 2: return L("东风", "E");
        case 3: return L("东南风", "SE");
        case 4: return L("南风", "S");
        case 5: return L("西南风", "SW");
        case 6: return L("西风", "W");
        default: return L("西北风", "NW");
    }
}

const char* aqiCategoryName(int usAqi) {
    if (usAqi <= 50) return L("优", "Good");
    if (usAqi <= 100) return L("中等", "Moderate");
    if (usAqi <= 150) return L("对敏感人群不健康", "Unhealthy for Sensitive Groups");
    if (usAqi <= 200) return L("不健康", "Unhealthy");
    if (usAqi <= 300) return L("非常不健康", "Very Unhealthy");
    return L("危险", "Hazardous");
}

size_t hourAt(const Forecast& forecast, int64_t now) {
    size_t i = 0;
    while (i + 1 < kHours && forecast.hours[i].time + 3600 <= now) ++i;
    return i;
}

size_t dayAt(const Forecast& forecast, int64_t now) {
    size_t i = 0;
    while (i + 1 < kDays && forecast.days[i + 1].date <= now) ++i;
    return i;
}

std::string formatTemperature(float celsius) {
    float value = settings::getBool(key::kFahrenheit) ? celsius * 9 / 5 + 32 : celsius;
    char text[16];
    std::snprintf(text, sizeof(text), "%ld°", std::lround(value));
    return text;
}

}  // namespace svc::weather
