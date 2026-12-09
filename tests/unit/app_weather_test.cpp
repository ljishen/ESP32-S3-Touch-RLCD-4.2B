// The Weather app: what it derives from a forecast, and the screens driven on a
// navigation stack without the shell. The states with no forecast at all (first
// load, no network, service down) cannot be held in the simulator, so they are
// driven and captured here, into build/host/shots/weather/state_*.png.
#include <cmath>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>

#include "apps/weather/weather.h"
#include "apps/weather/weather_model.h"
#include "core/l10n.h"
#include "gfx/icons.h"
#include "gfx/png.h"
#include "platform/host/host.h"
#include "svc/clock.h"
#include "svc/network.h"
#include "svc/settings.h"
#include "svc/weather.h"
#include "sys/console.h"
#include "sys/runtime.h"
#include "test.h"
#include "ui/nav_stack.h"
#include "ui/sheet.h"
#include "ui_controls_test_util.h"

namespace {

namespace wx = svc::weather;
namespace key = svc::settings::key;
using app::weather::HourCell;
using app::weather::Mode;

constexpr int64_t kNow = 1796737260;  // 2026-12-08 21:41 in Shanghai; the fixture is from 21:00

std::string fixture(const std::string& name) {
    std::string here = __FILE__;
    std::ifstream file(here.substr(0, here.rfind('/')) + "/../fixtures/" + name);
    CHECK(file.good());
    std::stringstream text;
    text << file.rdbuf();
    return text.str();
}

wx::Forecast recordedForecast() {
    wx::Forecast forecast;
    CHECK(wx::parseForecast(fixture("openmeteo_forecast.json"), forecast));
    return forecast;
}

bool near(float a, float b) {
    return std::fabs(a - b) < 0.01f;
}

// The `state` reply's value for a key, as written: 12, true, "上海".
std::string field(const std::string& key) {
    struct Capture : sys::console::Writer {
        std::string text;
        void line(std::string_view reply) override { text = reply; }
    } capture;
    sys::console::feed("state", capture);
    std::string mark = "\"" + key + "\":";
    size_t start = capture.text.find(mark);
    if (start == std::string::npos) return "<none>";
    start += mark.size();
    size_t end = capture.text.find(",\"", start);
    if (end == std::string::npos) end = capture.text.size() - 1;
    std::string value = capture.text.substr(start, end - start);
    if (value.size() >= 2 && value.front() == '"') value = value.substr(1, value.size() - 2);
    return value;
}

// The device with Weather open on a stack of its own, as the shell would hold it.
struct Rig {
    uitest::Stage stage;
    ui::NavStack nav;
    ui::ModalHost modals;
    bool internet = true;
    std::string places = "geocoding_shenzhen_zh.json";

    void boot() {
        core::setLanguage(core::Language::Chinese);
        host::reset();
        host::setWallClock(kNow);
        host::setRtc(kNow, true);
        host::setNetworks({{"Home", "", -55}});
        host::setHttpHandler([this](const hal::http::Request& request) {
            auto has = [&](const char* part) { return request.url.find(part) != std::string::npos; };
            hal::http::Response response;
            if (!internet) return response;
            response.status = 200;
            response.body = fixture(has("air-quality") ? "openmeteo_air.json"
                                    : has("geocoding") ? places
                                    : has("open-meteo") ? "openmeteo_forecast.json"
                                                        : "ip_uapis.json");
            return response;
        });
        svc::settings::begin();
        svc::clock::begin();
        svc::network::begin();
        wx::begin();
        nav.frame = modals.frame = stage.root.bounds();
        nav.setInsets(20, 12);
        stage.root.add(&nav);
        stage.root.add(&modals);
        modals.makeCurrent();
    }
    void join() {
        svc::network::join("Home", "");
        run(2000);
    }
    void open() {
        nav.push(app::weather::makeRoot(), false);
        run(200);
    }

    // Frames as the UI loop runs them: timers, animation, tick, layout.
    void run(uint32_t ms) {
        for (uint32_t t = 0; t < ms; t += 20) {
            stage.rest(20);
            sys::runPending();
        }
    }
    void shot(const char* name) {
        gfx::Canvas canvas(400, 300);
        stage.layout();
        stage.root.render(canvas);
        std::error_code error;
        std::filesystem::create_directories("shots/weather", error);
        CHECK(gfx::writePng((std::string("shots/weather/") + name + ".png").c_str(), canvas.asBitmap()));
    }
};

}  // namespace

TEST(app_weather_mode_and_notice) {
    using namespace app::weather;
    core::setLanguage(core::Language::Chinese);
    wx::Snapshot snapshot;
    CHECK(modeFor(snapshot, false) == Mode::Offline);
    CHECK(modeFor(snapshot, true) == Mode::Loading);  // connected: the fetch is about to start
    snapshot.state = wx::State::Loading;
    CHECK(modeFor(snapshot, true) == Mode::Loading);
    snapshot.state = wx::State::Failed;
    CHECK(modeFor(snapshot, true) == Mode::Failed);
    CHECK(modeFor(snapshot, false) == Mode::Offline);
    CHECK_EQ(noticeText(snapshot, false, 1000), std::string());

    // With data, the forecast stays whatever happens to the network.
    snapshot.hasData = true;
    snapshot.updatedAt = 1000;
    CHECK(modeFor(snapshot, false) == Mode::Content);
    CHECK(modeFor(snapshot, true) == Mode::Content);
    CHECK_EQ(noticeText(snapshot, true, 1000 + 20 * 60), std::string("更新失败 · 20 分钟前更新"));
    CHECK_EQ(noticeText(snapshot, false, 1000 + 20 * 60), std::string("无网络 · 20 分钟前更新"));
    snapshot.state = wx::State::Ready;
    CHECK_EQ(noticeText(snapshot, true, 1000 + 20 * 60), std::string());
    snapshot.stale = true;
    CHECK_EQ(noticeText(snapshot, true, 1000 + 200 * 60), std::string("3 小时前更新"));

    CHECK_EQ(updatedAgo(1000, 1000), std::string("刚刚更新"));
    CHECK_EQ(updatedAgo(1000, 900), std::string("刚刚更新"));  // a clock set back
    CHECK_EQ(updatedAgo(1000, 1000 + 59), std::string("刚刚更新"));
    CHECK_EQ(updatedAgo(1000, 1000 + 60), std::string("1 分钟前更新"));
    CHECK_EQ(updatedAgo(1000, 1000 + 59 * 60 + 59), std::string("59 分钟前更新"));
    CHECK_EQ(updatedAgo(1000, 1000 + 3600), std::string("1 小时前更新"));
    CHECK_EQ(updatedAgo(1000, 1000 + 86400 * 2 + 5), std::string("2 天前更新"));
    core::setLanguage(core::Language::English);
    CHECK_EQ(updatedAgo(1000, 1000), std::string("Updated just now"));
    CHECK_EQ(updatedAgo(1000, 1000 + 60), std::string("Updated 1 minute ago"));
    CHECK_EQ(updatedAgo(1000, 1000 + 7200), std::string("Updated 2 hours ago"));
    CHECK_EQ(noticeText(snapshot, false, 1000 + 86400), std::string("No network · Updated 1 day ago"));
    core::setLanguage(core::Language::Chinese);
}

TEST(app_weather_hour_cells_carry_sunrise_and_sunset) {
    using namespace app::weather;
    core::setLanguage(core::Language::Chinese);
    host::reset();
    svc::settings::begin();
    wx::Forecast forecast = recordedForecast();
    const int64_t fetched = forecast.hours[0].time;
    std::vector<HourCell> cells = hourCells(forecast, true, fetched);
    CHECK_EQ(cells.size(), size_t{26});
    CHECK_EQ(cells[0].label, std::string("现在"));
    CHECK_EQ(cells[0].value, std::string("24°"));
    CHECK_EQ(cells[1].label, std::string("22时"));
    CHECK_EQ(cells[3].label, std::string("0时"));
    // Below the threshold a chance of rain is not shown.
    CHECK_EQ(cells[5].precipitationPercent, 0);   // 24 %
    CHECK_EQ(cells[6].precipitationPercent, 33);
    // The sun rises at 06:51, in the hour that starts at 06:00.
    CHECK(cells[9].kind == HourCell::Kind::Hour);
    CHECK_EQ(cells[9].label, std::string("6时"));
    CHECK(cells[10].kind == HourCell::Kind::Sunrise);
    CHECK_EQ(cells[10].label, std::string("06:51"));
    CHECK_EQ(cells[10].value, std::string("日出"));
    CHECK_EQ(cells[11].label, std::string("7时"));
    CHECK(cells[22].kind == HourCell::Kind::Sunset);
    CHECK_EQ(cells[22].label, std::string("17:39"));
    CHECK_EQ(cells[21].label, std::string("17时"));
    CHECK_EQ(cells[25].label, std::string("20时"));

    cells = hourCells(forecast, false, fetched);
    CHECK_EQ(cells[1].label, std::string("下午10"));
    CHECK_EQ(cells[3].label, std::string("上午12"));
    CHECK_EQ(cells[10].label, std::string("6:51"));
    core::setLanguage(core::Language::English);
    CHECK_EQ(hourCells(forecast, false, fetched)[1].label, std::string("10PM"));
    CHECK_EQ(hourCells(forecast, false, fetched)[3].label, std::string("12AM"));
    CHECK_EQ(hourCells(forecast, true, fetched)[1].label, std::string("22:00"));
    CHECK_EQ(hourCells(forecast, true, fetched)[10].value, std::string("Sunrise"));
    core::setLanguage(core::Language::Chinese);

    // Three hours after the fetch the strip starts at the hour it is now.
    cells = hourCells(forecast, true, forecast.hours[3].time + 600);
    CHECK_EQ(cells[0].label, std::string("现在"));
    CHECK_EQ(cells.size(), size_t{23});

    // The place's own time, not the device's.
    forecast.utcOffsetSeconds = 0;
    CHECK_EQ(placeTime(forecast, forecast.days[1].sunrise, true), std::string("22:51"));
}

TEST(app_weather_day_rows_place_ranges_on_the_week) {
    using namespace app::weather;
    core::setLanguage(core::Language::Chinese);
    host::reset();
    svc::settings::begin();
    wx::Forecast forecast = recordedForecast();
    const int64_t fetched = forecast.hours[0].time;
    std::vector<DayRow> rows = dayRows(forecast, fetched);
    CHECK_EQ(rows.size(), size_t{7});
    CHECK_EQ(rows[0].name, std::string("今天"));
    CHECK_EQ(rows[1].name, std::string("周三"));
    CHECK_EQ(rows[6].name, std::string("周一"));
    CHECK_EQ(rows[0].low, std::string("23°"));
    CHECK_EQ(rows[0].high, std::string("28°"));
    // The week runs from 14.0 to 27.9 degrees.
    CHECK(near(rows[0].highAt, 1.0f));
    CHECK(near(rows[0].lowAt, (23.4f - 14.0f) / 13.9f));
    CHECK(near(rows[3].lowAt, 0.0f));
    CHECK(near(rows[3].highAt, (18.5f - 14.0f) / 13.9f));
    CHECK(rows[0].hasMarker);
    CHECK(near(rows[0].markerAt, (24.3f - 14.0f) / 13.9f));
    CHECK(!rows[1].hasMarker);
    CHECK_EQ(rows[0].precipitationPercent, 100);
    CHECK_EQ(rows[5].precipitationPercent, 0);  // 21 %
    // A day later, yesterday's row is gone and so is the marker it carried.
    rows = dayRows(forecast, forecast.days[1].date + 60);
    CHECK_EQ(rows.size(), size_t{6});
    CHECK_EQ(rows[0].name, std::string("今天"));
    CHECK(!rows[0].hasMarker);

    // A current temperature outside the week's range stays on the bar.
    forecast.current.temperatureC = 40;
    CHECK(near(dayRows(forecast, fetched)[0].markerAt, 1.0f));
    // A week of one temperature does not divide by zero.
    for (wx::Day& day : forecast.days) day.minC = day.maxC = 20;
    forecast.current.temperatureC = 20;
    rows = dayRows(forecast, fetched);
    CHECK(near(rows[0].lowAt, 0.0f));
    CHECK(near(rows[0].highAt, 0.0f));

    svc::settings::setBool(key::kFahrenheit, true);
    CHECK_EQ(dayRows(forecast, fetched)[0].high, std::string("68°"));
    svc::settings::setBool(key::kFahrenheit, false);
}

TEST(app_weather_scales_and_names) {
    using namespace app::weather;
    core::setLanguage(core::Language::Chinese);
    CHECK(near(aqiFraction(0), 0.0f));
    CHECK(near(aqiFraction(50), 1.0f / 6));
    CHECK(near(aqiFraction(75), 1.5f / 6));
    CHECK(near(aqiFraction(200), 4.0f / 6));
    CHECK(near(aqiFraction(250), 4.5f / 6));  // the fifth category is 100 wide
    CHECK(near(aqiFraction(400), 5.5f / 6));
    CHECK(near(aqiFraction(900), 1.0f));
    CHECK(near(aqiFraction(-5), 0.0f));

    CHECK_EQ(std::string(uvCategoryName(0)), std::string("低"));
    CHECK_EQ(std::string(uvCategoryName(2.4f)), std::string("低"));
    CHECK_EQ(std::string(uvCategoryName(2.6f)), std::string("中等"));
    CHECK_EQ(std::string(uvCategoryName(7)), std::string("高"));
    CHECK_EQ(std::string(uvCategoryName(10)), std::string("很高"));
    CHECK_EQ(std::string(uvCategoryName(11)), std::string("极高"));
    CHECK_EQ(std::string(humidityNote(20)), std::string("干燥"));
    CHECK_EQ(std::string(humidityNote(45)), std::string("舒适"));
    CHECK_EQ(std::string(humidityNote(70)), std::string("潮湿"));
    CHECK_EQ(std::string(humidityNote(95)), std::string("非常潮湿"));

    namespace icon = gfx::icon;
    CHECK(&conditionIcon(wx::Condition::Clear, true, 20) == &icon::sun_max_fill_20);
    CHECK(&conditionIcon(wx::Condition::Clear, false, 32) == &icon::moon_fill_32);
    CHECK(&conditionIcon(wx::Condition::PartlyCloudy, false, 56) == &icon::cloud_moon_fill_56);
    CHECK(&conditionIcon(wx::Condition::Unknown, true, 56) == &icon::cloud_fill_56);
    CHECK(&conditionIcon(wx::Condition::HeavySnow, true, 20) == &icon::snow_20);
}

TEST(app_weather_screen_without_data) {
    // No network at all.
    Rig rig;
    rig.boot();
    rig.open();
    CHECK_EQ(field("wx_mode"), std::string("offline"));
    CHECK_EQ(rig.nav.top()->title, std::string("天气"));
    rig.shot("state_offline");

    // Connected, the first fetch still out. (Restarting the network service drops
    // the weather service's connect observer, which holds the fetch back.)
    svc::network::begin();
    rig.join();
    CHECK_EQ(field("wx_mode"), std::string("loading"));
    rig.shot("state_loading");
    // The spinner turns: the screen keeps drawing.
    ui::clearScreenInvalid();
    rig.run(300);
    CHECK(ui::screenInvalid());

    // The service does not answer.
    rig.internet = false;
    wx::refresh();
    rig.run(200);
    CHECK_EQ(field("wx_mode"), std::string("failed"));
    rig.shot("state_failed");
    // Nothing moves on the failed screen.
    ui::clearScreenInvalid();
    rig.run(1000);
    CHECK(!ui::screenInvalid());

    // "Try Again", once the service is back.
    rig.internet = true;
    rig.stage.tap(200, 222);
    rig.run(500);
    CHECK_EQ(field("wx_mode"), std::string("content"));
    CHECK_EQ(field("wx_place"), std::string("上海"));
    CHECK_EQ(field("wx_temp"), std::string("24°"));
    CHECK_EQ(field("wx_hour_cells"), std::string("26"));
}

TEST(app_weather_screen_rests_and_reports_age) {
    Rig rig;
    rig.boot();
    rig.join();
    rig.open();
    CHECK_EQ(field("wx_mode"), std::string("content"));
    CHECK_EQ(field("wx_notice"), std::string());
    rig.run(500);
    ui::clearScreenInvalid();
    rig.run(3000);
    CHECK(!ui::screenInvalid());  // nothing changed: nothing to draw
    // A minute passing changes nothing either while the data is current.
    host::advance(60'000);
    rig.run(100);
    CHECK(!ui::screenInvalid());

    // Refreshes fail from here on: the forecast stays, with its age.
    rig.internet = false;
    host::advance(30 * 60'000);
    rig.run(100);
    CHECK_EQ(field("wx_mode"), std::string("content"));
    CHECK_EQ(field("wx_notice"), std::string("更新失败 · 31 分钟前更新"));
    ui::clearScreenInvalid();
    host::advance(60'000);
    rig.run(100);
    CHECK(ui::screenInvalid());  // the age counts minutes
    CHECK_EQ(field("wx_notice"), std::string("更新失败 · 32 分钟前更新"));

    // Stale after three hours.
    host::advance(180 * 60'000);
    rig.run(100);
    CHECK_EQ(field("wx_notice"), std::string("更新失败 · 3 小时前更新"));
    rig.shot("state_stale");
    rig.internet = true;
    wx::refresh();
    rig.run(200);
    CHECK_EQ(field("wx_notice"), std::string());
}

TEST(app_weather_pull_to_refresh_shows_for_a_moment) {
    Rig rig;
    rig.boot();
    rig.join();
    rig.open();
    rig.stage.finger.down(200, 80);
    rig.stage.finger.move(0, 180, 12);
    rig.stage.finger.rest(100);
    rig.stage.finger.up();
    // The answer is already in (the simulator fetches inline); the spinner still shows.
    CHECK_EQ(field("wx_refreshing"), std::string("true"));
    rig.run(300);
    CHECK_EQ(field("wx_refreshing"), std::string("true"));
    rig.run(1500);
    CHECK_EQ(field("wx_refreshing"), std::string("false"));
    CHECK_EQ(field("wx_scroll"), std::string("0"));
}

TEST(app_weather_city_search) {
    Rig rig;
    rig.boot();
    rig.join();
    rig.open();
    rig.stage.tap(374, 38);  // the search button in the bar
    rig.run(600);
    CHECK_EQ(rig.nav.depth(), size_t{2});
    CHECK_EQ(rig.nav.top()->title, std::string("城市"));
    CHECK_EQ(field("wx_search"), std::string("idle"));

    // Type "sz" and search.
    rig.stage.tap(200, 78);
    rig.run(600);
    CHECK_EQ(rig.modals.count(), size_t{1});
    rig.stage.tap(80, 182);   // s
    rig.stage.tap(80, 226);   // z
    rig.stage.tap(350, 270);  // return
    rig.run(600);
    CHECK_EQ(rig.modals.count(), size_t{0});
    CHECK_EQ(field("wx_query"), std::string("sz"));
    CHECK_EQ(field("wx_search"), std::string("results"));
    CHECK_EQ(field("wx_results"), std::string("8"));

    // The first result becomes the place, and the screen returns.
    rig.stage.tap(200, 205);
    rig.run(600);
    CHECK_EQ(rig.nav.depth(), size_t{1});
    CHECK_EQ(field("wx_auto"), std::string("false"));
    CHECK_EQ(field("wx_place"), std::string("深圳"));
    CHECK_EQ(svc::settings::getString(key::kWeatherCity), std::string("深圳"));

    // No match, then no answer.
    rig.stage.tap(374, 38);
    rig.run(600);
    rig.places = "geocoding_none.json";
    rig.stage.tap(200, 78);
    rig.run(600);
    rig.stage.tap(80, 226);
    rig.stage.tap(350, 270);
    rig.run(600);
    CHECK_EQ(field("wx_search"), std::string("empty"));
    rig.internet = false;
    rig.stage.tap(200, 78);
    rig.run(600);
    rig.stage.tap(350, 270);
    rig.run(600);
    CHECK_EQ(field("wx_search"), std::string("failed"));
    CHECK_EQ(field("wx_results"), std::string("0"));

    // "My Location" goes back to following the device.
    rig.internet = true;
    rig.stage.tap(200, 128);
    rig.run(600);
    CHECK_EQ(rig.nav.depth(), size_t{1});
    CHECK_EQ(field("wx_auto"), std::string("true"));
    CHECK_EQ(field("wx_place"), std::string("上海"));
}
