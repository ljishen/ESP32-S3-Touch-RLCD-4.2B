// Weather from Open-Meteo: current conditions, 24 hours, 7 days and air quality for a
// place found by IP or chosen by the user. snapshot(), version() and isDaylightNow()
// are thread-safe; everything else is called on the UI thread.
#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace svc::weather {

enum class Condition : uint8_t {
    Clear, PartlyCloudy, Cloudy, Fog, Drizzle, Rain, HeavyRain, FreezingRain,
    Snow, HeavySnow, Sleet, Thunderstorm, ThunderHail, Unknown,
};
Condition conditionFromWmo(int code);
const char* conditionName(Condition condition);  // localized
// Key of the icon to draw, e.g. "cloud_sun"; see weather.cpp for the full set.
const char* conditionIconName(Condition condition, bool day);

int beaufort(float metersPerSecond);
const char* windDirectionName(int degrees);  // localized 8-point compass
const char* aqiCategoryName(int usAqi);      // localized
// "21°", converted when the fahrenheit setting is on.
std::string formatTemperature(float celsius);

struct Current {
    float temperatureC = 0;
    float apparentC = 0;
    int humidityPercent = 0;
    Condition condition = Condition::Unknown;
    bool isDay = true;
    float windSpeedMs = 0;
    int windBeaufort = 0;
    int windDirectionDeg = 0;  // where the wind comes from
    float uvIndex = 0;
};
struct Hour {
    int64_t time = 0;  // UTC, start of the hour
    float temperatureC = 0;
    Condition condition = Condition::Unknown;
    int precipitationPercent = 0;
    bool isDay = true;
};
struct Day {
    int64_t date = 0;  // UTC instant of local midnight at the place
    Condition condition = Condition::Unknown;
    float maxC = 0;
    float minC = 0;
    int64_t sunrise = 0;
    int64_t sunset = 0;
    float uvIndexMax = 0;
    int precipitationPercent = 0;
};
struct Air {
    bool valid = false;  // air quality is optional: the forecast stands without it
    int usAqi = 0;
    float pm25 = 0;      // µg/m³
    const char* category() const { return aqiCategoryName(usAqi); }
};

inline constexpr size_t kHours = 24;
inline constexpr size_t kDays = 7;

struct Forecast {
    Current current;
    std::array<Hour, kHours> hours;  // from the hour of the fetch
    std::array<Day, kDays> days;     // from the day of the fetch
    int utcOffsetSeconds = 0;        // of the place, for showing its local times
};

// The hour and the day (at the place) that `now` falls in: a forecast ages
// between refreshes, so the first entries may be past. The last entry once
// they all are.
size_t hourAt(const Forecast& forecast, int64_t now);
size_t dayAt(const Forecast& forecast, int64_t now);

struct Place {
    std::string name;
    std::string admin1;   // province or state (AMap: province, city and district), may be empty
    std::string country;  // may be empty
    double latitude = 0;
    double longitude = 0;
};

enum class State : uint8_t { Idle, Loading, Ready, Failed };

struct Snapshot {
    State state = State::Idle;  // of the latest refresh; data below survives a failure
    bool hasData = false;
    bool stale = false;         // data older than 3 hours
    bool automatic = true;      // place follows the device's IP address
    std::string place;          // name of the place the data is for
    bool placeByIp = false;     // `place` was found by IP; after a change of `automatic` it is still the old one
    Forecast forecast;
    Air air;
    int64_t updatedAt = 0;      // UTC
};

// Requires svc::network::begin() to have run. Calling it again starts from nothing.
void begin();
Snapshot snapshot();
uint32_t version();
// Fetches now if connected (pull to refresh). Refreshes otherwise happen on connect
// and every 30 minutes.
void refresh();

// Place search. With an AMap key in settings, AMap finds addresses, estates and
// districts in China from pinyin ("kexingkexueyuan"); without one, Open-Meteo finds
// cities ("shenzhen", "Paris") in the UI language. Only the latest search reports
// back; ok is false when the request failed.
using SearchCallback = std::function<void(bool ok, const std::vector<Place>& places)>;
void search(const std::string& query, SearchCallback callback);
// The same search, blocking: for a worker (the assistant), never the UI thread.
// Thread-safe. False when the request failed.
bool findPlaces(const std::string& query, std::vector<Place>& out);
// What search() takes, for a search field's placeholder.
const char* searchHint();
// What to check when a search fails: the connection, and the AMap key when one is set.
const char* searchFailureHint();
// UI thread.
void choose(const Place& place);
void useAutomatic();

// Whether the sun is up at the forecast place, for the automatic appearance.
// True when there is no forecast to tell.
bool isDaylightNow();

// Parsers, strict: false when the body is malformed or lacks a required field, in
// which case `out` is untouched. Exposed for tests.
bool parseForecast(std::string_view body, Forecast& out);
bool parseAir(std::string_view body, Air& out);
bool parsePlaces(std::string_view body, std::vector<Place>& out);
// Accepts the uapis.cn and ipapi.co response shapes.
bool parseIpLocation(std::string_view body, Place& out);
// AMap input tips (kAmapTipsUrl).
bool parseAmapTips(std::string_view body, std::vector<Place>& out);

}  // namespace svc::weather
