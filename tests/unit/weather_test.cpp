#include <algorithm>
#include <cmath>
#include <fstream>
#include <sstream>

#include "core/l10n.h"
#include "platform/host/host.h"
#include "svc/battery.h"
#include "svc/network.h"
#include "svc/settings.h"
#include "svc/weather.h"
#include "sys/runtime.h"
#include "test.h"

namespace {

namespace weather = svc::weather;
namespace key = svc::settings::key;
using weather::Condition;
using weather::State;

constexpr uint32_t kMinute = 60'000;

void run(uint32_t ms) {
    sys::runPending();
    while (ms > 0) {
        uint32_t step = std::max<uint32_t>(1, std::min(ms, sys::nextTimerDelayMs()));
        host::advance(step);
        ms -= step;
        sys::runPending();
    }
}

// Real responses saved from the live services, next to this file's directory.
std::string fixture(const std::string& name) {
    std::string here = __FILE__;
    std::ifstream file(here.substr(0, here.rfind('/')) + "/../fixtures/" + name);
    CHECK(file.good());
    std::stringstream text;
    text << file.rdbuf();
    return text.str();
}

bool near(double a, double b) { return std::fabs(a - b) < 1e-3; }

std::string replaced(std::string text, const std::string& from, const std::string& to) {
    size_t at = text.find(from);
    CHECK(at != std::string::npos);
    return text.replace(at, from.size(), to);
}

// The services as scripted peers: which hosts answer, and what was asked.
struct Servers {
    bool uapis = true;
    bool ipapi = true;
    bool forecast = true;
    bool air = true;
    std::string forecastBody = fixture("openmeteo_forecast.json");
    std::vector<std::string> urls;

    int count(const std::string& part) const {
        return static_cast<int>(std::count_if(urls.begin(), urls.end(), [&](const std::string& url) {
            return url.find(part) != std::string::npos;
        }));
    }
    const std::string& last(const std::string& part) const {
        static const std::string kNone;
        for (auto it = urls.rbegin(); it != urls.rend(); ++it) {
            if (it->find(part) != std::string::npos) return *it;
        }
        return kNone;
    }
    void install() {
        host::setHttpHandler([this](const hal::http::Request& request) {
            const std::string& url = request.url;
            urls.push_back(url);
            auto has = [&](const char* part) { return url.find(part) != std::string::npos; };
            hal::http::Response response;
            response.status = 200;
            if (has("inputtips") && has("key=down")) {
                response.status = 503;
            } else if (has("inputtips") && has("key=bad")) {
                response.body = fixture("amap_bad_key.json");
            } else if (has("inputtips") && has("keywords=kexing")) {
                response.body = fixture("amap_tips_kexing.json");
            } else if (has("inputtips")) {
                response.body = fixture("amap_tips_none.json");
            } else if (has("uapis.cn") && uapis) {
                response.body = fixture("ip_uapis.json");
            } else if (has("ipapi.co") && ipapi) {
                response.body = fixture("ip_ipapi.json");
            } else if (has("api.open-meteo.com/v1/forecast") && forecast) {
                response.body = forecastBody;
            } else if (has("air-quality-api") && air) {
                response.body = fixture("openmeteo_air.json");
            } else if (has("geocoding-api") && has("name=shenzhen")) {
                response.body = fixture("geocoding_shenzhen_zh.json");
            } else if (has("geocoding-api") && has("name=Paris")) {
                response.body = fixture("geocoding_paris_en.json");
            } else if (has("geocoding-api") && has("name=zzzzqqqq")) {
                response.body = fixture("geocoding_none.json");
            } else {
                response.status = 503;
            }
            return response;
        });
    }
};

// Boots with Wi-Fi in range; the connection comes up about a second into run().
void boot(Servers& servers, const std::string& amapKey = "") {
    host::reset();
    host::setWallClock(1796735000);  // inside the fixture's first hour
    host::setNetworks({{"Home", "", -55}});
    servers.install();
    svc::settings::begin();
    svc::settings::setString(key::kAmapKey, amapKey);
    svc::battery::begin();  // low power mode follows the battery too
    svc::network::begin();
    weather::begin();
    svc::network::join("Home", "");
}

}  // namespace

TEST(weather_wmo_mapping) {
    struct Row {
        Condition condition;
        std::initializer_list<int> codes;
    };
    const Row table[] = {
        {Condition::Clear, {0, 1}},
        {Condition::PartlyCloudy, {2}},
        {Condition::Cloudy, {3}},
        {Condition::Fog, {45, 48}},
        {Condition::Drizzle, {51, 53, 55}},
        {Condition::Sleet, {56, 57}},
        {Condition::Rain, {61, 63, 80, 81}},
        {Condition::HeavyRain, {65, 82}},
        {Condition::FreezingRain, {66, 67}},
        {Condition::Snow, {71, 73, 77, 85}},
        {Condition::HeavySnow, {75, 86}},
        {Condition::Thunderstorm, {95}},
        {Condition::ThunderHail, {96, 99}},
        {Condition::Unknown, {-1, 4, 50, 100}},
    };
    for (const Row& row : table) {
        for (int code : row.codes) CHECK(weather::conditionFromWmo(code) == row.condition);
    }
    CHECK_EQ(std::string(weather::conditionIconName(Condition::Clear, true)), std::string("sun_max"));
    CHECK_EQ(std::string(weather::conditionIconName(Condition::Clear, false)), std::string("moon"));
    CHECK_EQ(std::string(weather::conditionIconName(Condition::PartlyCloudy, false)), std::string("cloud_moon"));
    CHECK_EQ(std::string(weather::conditionIconName(Condition::HeavySnow, true)), std::string("snow"));
    CHECK_EQ(std::string(weather::conditionIconName(Condition::ThunderHail, true)), std::string("cloud_bolt_rain"));

    core::setLanguage(core::Language::English);
    CHECK_EQ(std::string(weather::conditionName(Condition::HeavyRain)), std::string("Heavy Rain"));
    core::setLanguage(core::Language::Chinese);
    CHECK_EQ(std::string(weather::conditionName(Condition::HeavyRain)), std::string("大雨"));
}

TEST(weather_wind_air_and_temperature_helpers) {
    CHECK_EQ(weather::beaufort(0.0f), 0);
    CHECK_EQ(weather::beaufort(0.3f), 1);
    CHECK_EQ(weather::beaufort(2.16f), 2);
    CHECK_EQ(weather::beaufort(10.7f), 5);
    CHECK_EQ(weather::beaufort(40.0f), 12);

    host::reset();
    svc::settings::begin();
    CHECK_EQ(std::string(weather::windDirectionName(0)), std::string("北风"));
    CHECK_EQ(std::string(weather::windDirectionName(22)), std::string("北风"));
    CHECK_EQ(std::string(weather::windDirectionName(23)), std::string("东北风"));
    CHECK_EQ(std::string(weather::windDirectionName(134)), std::string("东南风"));
    CHECK_EQ(std::string(weather::windDirectionName(359)), std::string("北风"));
    CHECK_EQ(std::string(weather::aqiCategoryName(50)), std::string("优"));
    CHECK_EQ(std::string(weather::aqiCategoryName(72)), std::string("中等"));
    CHECK_EQ(std::string(weather::aqiCategoryName(301)), std::string("危险"));

    CHECK_EQ(weather::formatTemperature(21.4f), std::string("21°"));
    CHECK_EQ(weather::formatTemperature(-3.6f), std::string("-4°"));
    svc::settings::setBool(key::kFahrenheit, true);
    CHECK_EQ(weather::formatTemperature(21.4f), std::string("71°"));
}

TEST(weather_parses_live_forecast) {
    weather::Forecast f;
    CHECK(weather::parseForecast(fixture("openmeteo_forecast.json"), f));
    CHECK_EQ(f.utcOffsetSeconds, 28800);
    CHECK(near(f.current.temperatureC, 24.3));
    CHECK(near(f.current.apparentC, 29.0));
    CHECK_EQ(f.current.humidityPercent, 95);
    CHECK(f.current.condition == Condition::Cloudy);
    CHECK(!f.current.isDay);
    CHECK(near(f.current.windSpeedMs, 2.16));
    CHECK_EQ(f.current.windBeaufort, 2);
    CHECK_EQ(f.current.windDirectionDeg, 134);
    CHECK(near(f.current.uvIndex, 0));

    CHECK_EQ(f.hours[0].time, int64_t{1796734800});
    CHECK_EQ(f.hours[23].time, int64_t{1796734800 + 23 * 3600});
    CHECK(near(f.hours[23].temperatureC, 17.5));
    CHECK(f.hours[2].condition == Condition::Drizzle);
    CHECK_EQ(f.hours[12].precipitationPercent, 100);
    CHECK(!f.hours[9].isDay);
    CHECK(f.hours[10].isDay);

    CHECK_EQ(f.days[0].date, int64_t{1796659200});
    CHECK(f.days[0].condition == Condition::Thunderstorm);
    CHECK(near(f.days[0].maxC, 27.9));
    CHECK(near(f.days[0].minC, 23.4));
    CHECK_EQ(f.days[0].sunrise, int64_t{1796683876});
    CHECK_EQ(f.days[0].sunset, int64_t{1796722763});
    CHECK(near(f.days[0].uvIndexMax, 5.35));
    CHECK_EQ(f.days[0].precipitationPercent, 100);
    CHECK(f.days[6].condition == Condition::Drizzle);
    CHECK(near(f.days[6].minC, 15.5));
    CHECK_EQ(f.days[6].precipitationPercent, 24);

    weather::Air air;
    CHECK(weather::parseAir(fixture("openmeteo_air.json"), air));
    CHECK(air.valid);
    CHECK_EQ(air.usAqi, 72);
    CHECK(near(air.pm25, 29.6));
    CHECK_EQ(std::string(air.category()), std::string("中等"));
}

TEST(weather_parsing_is_strict) {
    const std::string body = fixture("openmeteo_forecast.json");
    weather::Forecast f;
    f.utcOffsetSeconds = 42;
    const std::string broken[] = {
        "",
        "not json",
        "{}",
        body.substr(0, body.size() / 2),
        body.substr(0, body.size() - 1),
        replaced(body, "\"utc_offset_seconds\":28800,", ""),
        replaced(body, "\"apparent_temperature\":29.0,", ""),
        replaced(body, "\"weather_code\":3,", "\"weather_code\":\"3\","),
        // 23 hours instead of 24.
        replaced(body, "17.8,17.5]", "17.8]"),
        // 6 sunsets instead of 7.
        replaced(body, ",1797241272]", "]"),
        replaced(body, "\"temperature_2m_min\":[23.4,", "\"temperature_2m_min\":[null,"),
    };
    for (const std::string& text : broken) {
        CHECK(!weather::parseForecast(text, f));
        CHECK_EQ(f.utcOffsetSeconds, 42);  // never partially applied
    }
    // Nulls where a model has no figure are not errors.
    std::string sparse = replaced(body, "\"precipitation_probability\":[3,", "\"precipitation_probability\":[null,");
    sparse = replaced(sparse, "\"uv_index\":0.00", "\"uv_index\":null");
    CHECK(weather::parseForecast(sparse, f));
    CHECK_EQ(f.hours[0].precipitationPercent, 0);
    CHECK(near(f.current.uvIndex, 5.35));  // today's maximum stands in

    weather::Air air;
    CHECK(!weather::parseAir("{\"current\":{\"us_aqi\":72}}", air));
    CHECK(!weather::parseAir("{\"current\":{\"us_aqi\":72,\"pm2_5\":29.6}", air));
    CHECK(!air.valid);
}

TEST(weather_parses_places_and_ip_location) {
    std::vector<weather::Place> places;
    CHECK(weather::parsePlaces(fixture("geocoding_shenzhen_zh.json"), places));
    CHECK(places.size() >= 1 && places.size() <= 8);
    CHECK_EQ(places[0].name, std::string("深圳"));
    CHECK_EQ(places[0].admin1, std::string("广东"));
    CHECK_EQ(places[0].country, std::string("中国"));
    CHECK(near(places[0].latitude, 22.54554));
    CHECK(near(places[0].longitude, 114.0683));

    CHECK(weather::parsePlaces(fixture("geocoding_paris_en.json"), places));
    CHECK_EQ(places[0].name, std::string("Paris"));
    CHECK_EQ(places[0].country, std::string("France"));
    CHECK(weather::parsePlaces(fixture("geocoding_none.json"), places));
    CHECK(places.empty());
    CHECK(!weather::parsePlaces("{\"results\":[{\"name\":\"X\",\"latitude\":1}]}", places));
    CHECK(!weather::parsePlaces("[]", places));
    CHECK(!weather::parsePlaces("{\"results\":[", places));

    weather::Place place;
    CHECK(weather::parseIpLocation(fixture("ip_uapis.json"), place));
    CHECK_EQ(place.name, std::string("上海"));
    CHECK(near(place.latitude, 31.22249));
    CHECK(near(place.longitude, 121.5447));
    CHECK(weather::parseIpLocation(fixture("ip_ipapi.json"), place));
    CHECK_EQ(place.name, std::string("Hong Kong"));
    CHECK(near(place.latitude, 22.27832));
    CHECK(weather::parseIpLocation("{\"latitude\":30.25,\"longitude\":120.17,\"region\":\"中国 浙江 杭州市 西湖区\"}", place));
    CHECK_EQ(place.name, std::string("杭州"));
    // ipapi.co when rate limited.
    CHECK(!weather::parseIpLocation("{\"error\":true,\"reason\":\"RateLimited\"}", place));
    CHECK(!weather::parseIpLocation("{\"latitude\":\"31.2\",\"longitude\":121.5}", place));
    CHECK_EQ(place.name, std::string("杭州"));
}

TEST(weather_parses_amap) {
    std::vector<weather::Place> places;
    CHECK(weather::parseAmapTips(fixture("amap_tips_kexing.json"), places));
    CHECK_EQ(places.size(), size_t{10});
    CHECK_EQ(places[0].name, std::string("南山科兴科学园"));
    CHECK_EQ(places[0].admin1, std::string("广东省深圳市南山区"));
    CHECK(near(places[0].latitude, 22.548276));
    CHECK(near(places[0].longitude, 113.943406));
    CHECK(weather::parseAmapTips(fixture("amap_tips_none.json"), places));
    CHECK(places.empty());
    CHECK(!weather::parseAmapTips(fixture("amap_bad_key.json"), places));
    CHECK(!weather::parseAmapTips("{\"status\":\"1\",\"tips\":[", places));
    // A tip that only echoes the query has no location; neither may a broken one.
    CHECK(weather::parseAmapTips("{\"status\":\"1\",\"tips\":[{\"name\":\"X\",\"location\":[]},"
                                 "{\"name\":\"Y\",\"location\":\"113.9,\"}]}",
                                 places));
    CHECK(places.empty());
}

TEST(weather_search_with_an_amap_key) {
    Servers servers;
    boot(servers, "k+1");
    run(2000);
    CHECK_EQ(weather::snapshot().place, std::string("上海"));  // located by IP all the same
    CHECK_EQ(servers.count("amap.com"), 0);

    std::vector<weather::Place> found;
    bool searchOk = false;
    auto collect = [&](bool ok, const std::vector<weather::Place>& places) {
        searchOk = ok;
        found = places;
    };
    // With a key, AMap alone, from pinyin.
    weather::search("kexing", collect);
    CHECK(searchOk);
    CHECK_EQ(found.size(), size_t{10});
    CHECK_EQ(found[0].name, std::string("南山科兴科学园"));
    CHECK(servers.last("inputtips").find("key=k%2B1&keywords=kexing") != std::string::npos);
    weather::search("zzzzqqqq", collect);
    CHECK(searchOk);
    CHECK(found.empty());
    CHECK_EQ(servers.count("amap.com"), 2);
    CHECK_EQ(servers.count("geocoding-api"), 0);

    // A key AMap refuses, or AMap out of reach: the search fails, to be tried again.
    svc::settings::setString(key::kAmapKey, "bad");
    weather::search("kexing", collect);
    CHECK(!searchOk);
    svc::settings::setString(key::kAmapKey, "down");
    weather::search("kexing", collect);
    CHECK(!searchOk);

    // No key: AMap is not asked.
    svc::settings::setString(key::kAmapKey, "");
    weather::search("shenzhen", collect);
    CHECK(searchOk);
    CHECK(!found.empty() && found[0].name == "深圳");
    CHECK_EQ(servers.count("amap.com"), 4);

    weather::choose(weather::Place{"南山科兴科学园", "", "", 22.548276, 113.943406});
    CHECK_EQ(weather::snapshot().place, std::string("南山科兴科学园"));
    CHECK(servers.last("/v1/forecast").find("latitude=22.5483&longitude=113.9434") != std::string::npos);
}

TEST(weather_fetches_on_connect) {
    Servers servers;
    boot(servers);
    CHECK(weather::snapshot().state == State::Idle);
    CHECK(!weather::snapshot().hasData);
    CHECK(weather::isDaylightNow());  // nothing known: assume day
    uint32_t before = weather::version();
    run(2000);

    weather::Snapshot snap = weather::snapshot();
    CHECK(snap.state == State::Ready);
    CHECK(snap.hasData);
    CHECK(!snap.stale);
    CHECK(snap.automatic);
    CHECK_EQ(snap.place, std::string("上海"));
    CHECK(near(snap.forecast.current.temperatureC, 24.3));
    CHECK(snap.air.valid);
    CHECK_EQ(snap.air.usAqi, 72);
    CHECK(snap.updatedAt >= 1796735000 && snap.updatedAt <= 1796735002);
    CHECK(weather::version() != before);

    CHECK_EQ(servers.count("uapis.cn"), 1);
    CHECK_EQ(servers.count("ipapi.co"), 0);
    const std::string& url = servers.last("/v1/forecast");
    for (const char* part : {"latitude=31.2225&", "longitude=121.5447", "timezone=auto", "forecast_days=7",
                             "wind_speed_unit=ms", "uv_index", "precipitation_probability_max"}) {
        CHECK(url.find(part) != std::string::npos);
    }
    CHECK(servers.last("air-quality").find("latitude=31.2225&longitude=121.5447") != std::string::npos);
}

TEST(weather_location_falls_back) {
    Servers servers;
    servers.uapis = false;
    boot(servers);
    run(2000);
    CHECK(weather::snapshot().state == State::Ready);
    CHECK_EQ(weather::snapshot().place, std::string("Hong Kong"));
    CHECK(servers.last("/v1/forecast").find("latitude=22.2783&longitude=114.1747") != std::string::npos);

    Servers nowhere;
    nowhere.uapis = nowhere.ipapi = false;
    boot(nowhere);
    run(2000);
    CHECK(weather::snapshot().state == State::Failed);
    CHECK(!weather::snapshot().hasData);
    CHECK_EQ(nowhere.count("open-meteo"), 0);
}

TEST(weather_air_quality_is_optional) {
    Servers servers;
    servers.air = false;
    boot(servers);
    run(2000);
    CHECK(weather::snapshot().state == State::Ready);
    CHECK(!weather::snapshot().air.valid);
}

TEST(weather_refresh_schedule) {
    Servers servers;
    boot(servers);
    run(2000);
    CHECK_EQ(servers.count("/v1/forecast"), 1);
    run(29 * kMinute);
    CHECK_EQ(servers.count("/v1/forecast"), 1);
    run(2 * kMinute);
    CHECK_EQ(servers.count("/v1/forecast"), 2);
    // The place is located once per connection.
    CHECK_EQ(servers.count("uapis.cn"), 1);

    weather::refresh();  // pull to refresh restarts the period
    CHECK_EQ(servers.count("/v1/forecast"), 3);
    run(29 * kMinute);
    CHECK_EQ(servers.count("/v1/forecast"), 3);

    // Low Power Mode stretches the period to two hours from the last refresh,
    // also for the one that was already due.
    svc::settings::setBool(key::kLowPower, true);
    run(2 * kMinute);
    CHECK_EQ(servers.count("/v1/forecast"), 3);
    run(89 * kMinute);
    CHECK_EQ(servers.count("/v1/forecast"), 4);
    // Leaving it brings back the half hour within one.
    run(31 * kMinute);
    svc::settings::setBool(key::kLowPower, false);
    CHECK_EQ(servers.count("/v1/forecast"), 4);
    run(30 * kMinute);
    CHECK_EQ(servers.count("/v1/forecast"), 5);
}

TEST(weather_failures_retry_and_keep_data) {
    Servers servers;
    boot(servers);
    run(2000);
    servers.forecastBody = servers.forecastBody.substr(0, 900);  // cut mid-transfer
    weather::refresh();

    weather::Snapshot snap = weather::snapshot();
    CHECK(snap.state == State::Failed);
    CHECK(snap.hasData);
    CHECK(near(snap.forecast.current.temperatureC, 24.3));
    CHECK_EQ(snap.place, std::string("上海"));
    int base = servers.count("/v1/forecast");

    // Retries after 2, 5 and 15 minutes, then at the normal period.
    const uint32_t delays[] = {2, 5, 15, 30, 30};
    for (size_t i = 0; i < std::size(delays); ++i) {
        run((delays[i] - 1) * kMinute);
        CHECK_EQ(servers.count("/v1/forecast"), base + static_cast<int>(i));
        run(kMinute);
        CHECK_EQ(servers.count("/v1/forecast"), base + static_cast<int>(i) + 1);
    }
    CHECK(!weather::snapshot().stale);  // 82 minutes old

    run(100 * kMinute);
    CHECK(weather::snapshot().stale);  // over 3 hours since the last good fetch
    CHECK(weather::snapshot().hasData);

    servers.forecastBody = fixture("openmeteo_forecast.json");
    weather::refresh();
    CHECK(weather::snapshot().state == State::Ready);
    CHECK(!weather::snapshot().stale);
    // Back to the normal period, and the retry sequence starts over.
    base = servers.count("/v1/forecast");
    run(29 * kMinute);
    CHECK_EQ(servers.count("/v1/forecast"), base);
    servers.forecast = false;
    run(kMinute);
    CHECK_EQ(servers.count("/v1/forecast"), base + 1);
    run(2 * kMinute);
    CHECK_EQ(servers.count("/v1/forecast"), base + 2);
}

TEST(weather_failures_in_low_power_wait_the_long_period) {
    Servers servers;
    boot(servers);
    run(2000);
    svc::settings::setBool(key::kLowPower, true);
    servers.forecast = false;
    weather::refresh();
    int base = servers.count("/v1/forecast");
    run(22 * kMinute);  // the retries after 2, 5 and 15 minutes
    CHECK_EQ(servers.count("/v1/forecast"), base + 3);
    // Then two hours from the last attempt, not every half hour.
    run(119 * kMinute);
    CHECK_EQ(servers.count("/v1/forecast"), base + 3);
    run(30 * kMinute);
    CHECK_EQ(servers.count("/v1/forecast"), base + 4);
    run(80 * kMinute);  // the forecast is over two hours old: still the long period
    CHECK_EQ(servers.count("/v1/forecast"), base + 4);
}

TEST(weather_waits_for_the_network) {
    Servers servers;
    host::reset();
    servers.install();
    svc::settings::begin();
    svc::network::begin();
    weather::begin();
    weather::refresh();
    run(60 * kMinute);
    CHECK(weather::snapshot().state == State::Idle);
    CHECK(servers.urls.empty());

    host::setNetworks({{"Home", "", -55}});
    svc::network::join("Home", "");
    run(2000);
    CHECK(weather::snapshot().state == State::Ready);

    // A dropped connection stops the refreshes; coming back fetches at once and
    // locates again, since the new connection may be somewhere else.
    host::setNetworks({});
    run(90 * kMinute);
    CHECK_EQ(servers.count("/v1/forecast"), 1);
    host::setNetworks({{"Home", "", -55}});
    run(6 * kMinute);
    CHECK_EQ(servers.count("/v1/forecast"), 2);
    CHECK_EQ(servers.count("uapis.cn"), 2);
}

TEST(weather_search_and_choose) {
    Servers servers;
    boot(servers);
    run(2000);

    std::vector<weather::Place> found;
    int calls = 0;
    bool searchOk = false;
    auto collect = [&](bool ok, const std::vector<weather::Place>& places) {
        ++calls;
        searchOk = ok;
        found = places;
    };
    weather::search("shenzhen", collect);
    CHECK_EQ(calls, 1);
    CHECK(searchOk);
    CHECK_EQ(found[0].name, std::string("深圳"));
    CHECK(servers.last("geocoding-api").find("language=zh") != std::string::npos);
    CHECK(servers.last("geocoding-api").find("count=8") != std::string::npos);

    weather::search("zzzzqqqq", collect);
    CHECK(searchOk);
    CHECK(found.empty());
    weather::search("New York & co", collect);  // the fake server has no answer: 503
    CHECK(!searchOk);
    CHECK(servers.last("geocoding-api").find("name=New%20York%20%26%20co") != std::string::npos);

    core::setLanguage(core::Language::English);
    weather::search("Paris", collect);
    CHECK(servers.last("geocoding-api").find("language=en") != std::string::npos);
    CHECK_EQ(found[0].name, std::string("Paris"));
    core::setLanguage(core::Language::Chinese);
    CHECK_EQ(calls, 4);

    weather::search("shenzhen", collect);
    int ipRequests = servers.count("uapis.cn");
    weather::choose(found[0]);
    weather::Snapshot snap = weather::snapshot();
    CHECK(snap.state == State::Ready);
    CHECK(!snap.automatic);
    CHECK_EQ(snap.place, std::string("深圳"));
    CHECK(servers.last("/v1/forecast").find("latitude=22.5455&longitude=114.0683") != std::string::npos);
    CHECK_EQ(servers.count("uapis.cn"), ipRequests);
    CHECK(!svc::settings::getBool(key::kWeatherAuto));
    CHECK_EQ(svc::settings::getString(key::kWeatherCity), std::string("深圳"));
    CHECK_EQ(svc::settings::getString(key::kWeatherLat), std::string("22.5455"));
    CHECK_EQ(svc::settings::getString(key::kWeatherLon), std::string("114.0683"));

    // The choice survives a restart of the service.
    weather::begin();
    CHECK_EQ(weather::snapshot().place, std::string("深圳"));
    CHECK_EQ(servers.count("uapis.cn"), ipRequests);

    // Until the next forecast comes, the place shown is still the chosen one, and says so.
    CHECK(!weather::snapshot().placeByIp);
    host::holdWorkers(true);
    weather::useAutomatic();
    CHECK(weather::snapshot().automatic && !weather::snapshot().placeByIp);
    host::holdWorkers(false);
    while (host::heldWorkers() > 0) host::runHeldWorker();
    run(0);
    CHECK(weather::snapshot().automatic && weather::snapshot().placeByIp);
    CHECK_EQ(weather::snapshot().place, std::string("上海"));
    CHECK(svc::settings::getBool(key::kWeatherAuto));
}

TEST(weather_daylight) {
    Servers servers;
    boot(servers);
    run(2000);
    // Fixture: today's sun is up 1796683876..1796722763, tomorrow's from 1796770313.
    CHECK(!weather::isDaylightNow());  // 1796735000: evening
    host::setWallClock(1796683875);
    CHECK(!weather::isDaylightNow());
    host::setWallClock(1796683876);
    CHECK(weather::isDaylightNow());
    host::setWallClock(1796722763);
    CHECK(!weather::isDaylightNow());
    host::setWallClock(1796770400);
    CHECK(weather::isDaylightNow());
    // Outside the forecast the current observation decides (night in the fixture).
    host::setWallClock(1900000000);
    CHECK(!weather::isDaylightNow());
}
