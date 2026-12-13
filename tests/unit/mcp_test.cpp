#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "core/json.h"
#include "platform/host/host.h"
#include "svc/alarms.h"
#include "svc/assistant.h"
#include "svc/audio.h"
#include "svc/battery.h"
#include "svc/climate.h"
#include "svc/clock.h"
#include "svc/mcp.h"
#include "svc/network.h"
#include "svc/notify.h"
#include "svc/settings.h"
#include "svc/weather.h"
#include "sys/runtime.h"
#include "test.h"

namespace {

using core::Json;
namespace mcp = svc::mcp;

void run(uint32_t ms) {
    sys::runPending();
    while (ms > 0) {
        const uint32_t step = std::max<uint32_t>(1, std::min(ms, sys::nextTimerDelayMs()));
        host::advance(step);
        ms -= step;
        sys::runPending();
    }
}

void boot() {
    host::reset();
    host::setWallClock(core::fromCivil({2026, 12, 8, 9, 5, 0, 0}, 8 * 3600));
    host::setClimate(23.5f, 48.0f);
    host::setBatteryMillivolts(3900);
    svc::settings::begin();
    svc::clock::begin();
    svc::notify::begin();
    svc::battery::begin();
    svc::climate::begin();
    svc::network::begin();
    svc::weather::begin();
    svc::audio::begin();
    svc::alarms::begin();
    svc::assistant::begin();
    run(100);
}

Json request(int id, const char* method, Json params = Json()) {
    Json r = Json::object();
    r.set("jsonrpc", "2.0").set("id", id).set("method", method);
    if (!params.isNull()) r.set("params", params);
    return r;
}

Json call(const char* tool, Json arguments = Json()) {
    Json params = Json::object();
    params.set("name", tool);
    if (!arguments.isNull()) params.set("arguments", arguments);
    return mcp::handle(request(7, "tools/call", params));
}

// The text of a successful call; "!" + text when the tool reported an error.
std::string text(const Json& response) {
    const Json& result = response["result"];
    CHECK(result["content"][0]["type"].asString() == "text");
    return (result["isError"].asBool() ? "!" : "") + result["content"][0]["text"].asString();
}

// A few apps as the shell would offer them.
void offerScreens(std::function<void(const std::string&, const std::string&)> open) {
    mcp::addScreenTool({{"clock", "时钟, Clock", {"timer", "alarm"}},
                        {"weather", "天气, Weather", {}},
                        {"home", "家居, Home", {}},
                        {"settings", "设置, Settings", {"wifi", "weather"}}},
                       0, std::move(open));
}

int errorCode(const Json& response) { return static_cast<int>(response["error"]["code"].asInt()); }

}  // namespace

TEST(mcp_initialize_describes_the_server) {
    boot();
    const Json r = mcp::handle(request(1, "initialize", Json::object()));
    CHECK_EQ(r["jsonrpc"].asString(), std::string("2.0"));
    CHECK_EQ(r["id"].asInt(), 1);
    CHECK_EQ(r["result"]["protocolVersion"].asString(), std::string("2024-11-05"));
    CHECK(r["result"]["capabilities"]["tools"].isObject());
    CHECK_EQ(r["result"]["serverInfo"]["name"].asString(), std::string("ESP32-S3-Touch-RLCD-4.2B"));
    CHECK(!r["result"]["serverInfo"]["version"].asString().empty());
}

TEST(mcp_lists_every_tool_with_a_schema) {
    boot();
    offerScreens({});
    const Json r = mcp::handle(Json::object().set("jsonrpc", "2.0").set("id", "abc").set("method", "tools/list"));
    CHECK_EQ(r["id"].asString(), std::string("abc"));
    const char* expected[] = {"self.get_device_status", "self.audio_speaker.set_volume", "self.alarm.add",
                              "self.alarm.list",        "self.alarm.remove",             "self.timer.start",
                              "self.timer.cancel",      "self.music.control",            "self.display.set_appearance",
                              "self.weather.get",       "self.weather.set_location",     "self.store.list",
                              "self.store.show",        "self.store.install",            "self.store.remove",             "self.screen.open"};
    const Json& tools = r["result"]["tools"];
    CHECK_EQ(tools.size(), std::size(expected));
    for (size_t i = 0; i < tools.size() && i < std::size(expected); ++i) {
        CHECK_EQ(tools[i]["name"].asString(), std::string(expected[i]));
        CHECK(!tools[i]["description"].asString().empty());
        CHECK_EQ(tools[i]["inputSchema"]["type"].asString(), std::string("object"));
        CHECK(tools[i]["inputSchema"]["properties"].isObject());
    }
    CHECK_EQ(tools[2]["inputSchema"]["required"].size(), 2u);
}

TEST(mcp_errors_follow_json_rpc) {
    boot();
    // Notifications and requests without an id are not answered.
    CHECK(mcp::handle(request(1, "notifications/initialized")).isNull());
    CHECK(mcp::handle(Json::object().set("jsonrpc", "2.0").set("method", "tools/list")).isNull());
    CHECK_EQ(errorCode(mcp::handle(Json::object().set("id", 1).set("method", "tools/list"))), -32600);
    CHECK_EQ(errorCode(mcp::handle(request(1, "resources/list"))), -32601);
    CHECK_EQ(errorCode(call("self.no_such_tool")), -32601);
    CHECK_EQ(errorCode(mcp::handle(request(1, "tools/call", Json::object()))), -32602);
    CHECK_EQ(errorCode(mcp::handle(request(1, "tools/call"))), -32602);
    CHECK_EQ(errorCode(call("self.audio_speaker.set_volume")), -32602);  // missing
    CHECK_EQ(errorCode(call("self.audio_speaker.set_volume", Json::object().set("volume", "loud"))), -32602);
    CHECK_EQ(errorCode(call("self.audio_speaker.set_volume", Json::object().set("volume", 101))), -32602);
    CHECK_EQ(errorCode(call("self.audio_speaker.set_volume", Json::object().set("volume", 12.5))), -32602);
    offerScreens({});
    CHECK_EQ(errorCode(call("self.screen.open", Json::object().set("app", "terminal"))), -32602);
    CHECK_EQ(errorCode(call("self.alarm.add", Json::object().set("hour", 7).set("minute", 60))), -32602);
    Json params = Json::object();
    params.set("name", "self.alarm.list").set("arguments", "none");
    CHECK_EQ(errorCode(mcp::handle(request(1, "tools/call", params))), -32602);
    const Json error = call("self.no_such_tool");
    CHECK_EQ(error["id"].asInt(), 7);
    CHECK(!error["error"]["message"].asString().empty());
    CHECK(!error.has("result"));
}

TEST(mcp_registered_tools_can_be_called_and_replaced) {
    boot();
    mcp::add({"test.echo", "Echo", Json::object().set("type", "object"),
              [](const Json& a) { return mcp::Result{a["word"].asString(), false}; }});
    CHECK_EQ(text(call("test.echo", Json::object().set("word", "hi"))), std::string("hi"));
    mcp::add({"test.echo", "Echo", Json::object().set("type", "object"),
              [](const Json&) { return mcp::Result{"nope", true}; }});
    CHECK_EQ(text(call("test.echo")), std::string("!nope"));
    mcp::add({"test.echo", "Echo", Json::object(), {}});
    CHECK_EQ(errorCode(call("test.echo")), -32603);
}

TEST(mcp_device_status_reports_sensors) {
    boot();
    svc::audio::setVolume(35);
    const Json status = Json::parse(text(call("self.get_device_status")));
    CHECK(status["temperature_c"].asDouble() > 23.4 && status["temperature_c"].asDouble() < 23.6);
    CHECK_EQ(status["humidity_percent"].asInt(), 48);
    CHECK(status["battery_percent"].asInt() > 0 && status["battery_percent"].asInt() <= 100);
    CHECK_EQ(status["volume_percent"].asInt(), 35);
    CHECK_EQ(status["wifi"]["connected"].asBool(true), false);
    CHECK_EQ(status["local_time"].asString(), std::string("2026-12-08T09:05:00"));
}

TEST(mcp_set_volume_applies_it) {
    boot();
    CHECK_EQ(Json::parse(text(call("self.audio_speaker.set_volume", Json::object().set("volume", 20))))["volume_percent"].asInt(), 20);
    CHECK_EQ(host::volume(), 20);
    CHECK_EQ(svc::settings::getInt(svc::settings::key::kVolume), 20);
}

TEST(mcp_alarm_tools_add_list_remove) {
    boot();
    Json days = Json::array();
    days.push("mon").push("sun");
    const Json added = Json::parse(text(call(
        "self.alarm.add", Json::object().set("hour", 6).set("minute", 45).set("label", "run").set("repeat", days))));
    const int id = static_cast<int>(added["id"].asInt());
    CHECK(id > 0);
    const std::vector<svc::alarms::Alarm> alarms = svc::alarms::snapshot().alarms;
    CHECK_EQ(alarms.size(), 1u);
    CHECK_EQ(alarms[0].hour, 6);
    CHECK_EQ(alarms[0].minute, 45);
    CHECK_EQ(alarms[0].repeat, 0x41);
    CHECK_EQ(alarms[0].label, std::string("run"));

    const Json list = Json::parse(text(call("self.alarm.list")));
    CHECK_EQ(list.size(), 1u);
    CHECK_EQ(list[0]["id"].asInt(), id);
    CHECK_EQ(list[0]["repeat"].dump(), std::string("[\"mon\",\"sun\"]"));
    CHECK(list[0]["enabled"].asBool());

    CHECK_EQ(text(call("self.alarm.remove", Json::object().set("id", id))), std::string("Removed"));
    CHECK(svc::alarms::snapshot().alarms.empty());
    CHECK(text(call("self.alarm.remove", Json::object().set("id", id)))[0] == '!');

    for (size_t i = 0; i < svc::alarms::kMaxAlarms; ++i) call("self.alarm.add", Json::object().set("hour", 1).set("minute", 2));
    CHECK(text(call("self.alarm.add", Json::object().set("hour", 1).set("minute", 2)))[0] == '!');
}

TEST(mcp_timer_tools_start_and_cancel) {
    boot();
    call("self.timer.start", Json::object().set("seconds", 90));
    run(1000);
    CHECK(svc::alarms::snapshot().timer.state == svc::alarms::TimerState::Running);
    CHECK_EQ(svc::alarms::snapshot().timer.remainingMs, 89000u);
    call("self.timer.cancel");
    CHECK(svc::alarms::snapshot().timer.state == svc::alarms::TimerState::Idle);
}

TEST(mcp_music_control_drives_the_player) {
    boot();
    const Json played = Json::parse(text(call("self.music.control", Json::object().set("action", "play_radio").set("station", 2))));
    CHECK_EQ(played["title"].asString(), std::string("音乐之声"));
    CHECK_EQ(host::mediaSource(), std::string("http://ngcdn001.cnr.cn/live/yyzs/index.m3u8"));
    call("self.music.control", Json::object().set("action", "next"));
    CHECK_EQ(svc::audio::snapshot().index, 3);
    call("self.music.control", Json::object().set("action", "previous"));
    CHECK_EQ(svc::audio::snapshot().index, 2);
    call("self.music.control", Json::object().set("action", "pause"));
    CHECK(svc::audio::snapshot().state == svc::audio::PlayState::Stopped);
    call("self.music.control", Json::object().set("action", "play"));
    CHECK(svc::audio::snapshot().state == svc::audio::PlayState::Playing);
    // Without a station, the last one used.
    svc::audio::stop();
    call("self.music.control", Json::object().set("action", "play_radio"));
    CHECK_EQ(svc::audio::snapshot().index, 2);
    // What is lined up asks for the conversation to end; pausing does not.
    bool ends = false;
    mcp::handle(request(8, "tools/call", Json::object().set("name", "self.music.control")
                                             .set("arguments", Json::object().set("action", "play_radio"))), &ends);
    CHECK(ends);
    mcp::handle(request(9, "tools/call", Json::object().set("name", "self.music.control")
                                             .set("arguments", Json::object().set("action", "pause"))), &ends);
    CHECK(!ends);
    // A station saved by a firmware with a longer list: the last one now.
    svc::audio::stop();
    svc::settings::setInt(svc::settings::key::kLastStation, 15);
    call("self.music.control", Json::object().set("action", "play_radio"));
    CHECK_EQ(svc::audio::snapshot().index, 9);
}

TEST(mcp_screen_open_goes_through_the_shell_hook_on_the_ui_turn) {
    boot();
    offerScreens({});
    CHECK(text(call("self.screen.open", Json::object().set("app", "weather")))[0] == '!');
    std::vector<std::pair<std::string, std::string>> opened;
    offerScreens([&](const std::string& app, const std::string& route) { opened.emplace_back(app, route); });
    CHECK_EQ(text(call("self.screen.open", Json::object().set("app", "weather"))), std::string("Opened"));
    CHECK(opened.empty());  // posted, not called from the session's thread
    sys::runPending();
    CHECK_EQ(opened.size(), 1u);
    CHECK_EQ(opened[0].first, std::string("weather"));
    CHECK_EQ(opened[0].second, std::string(""));
    offerScreens({});
}

TEST(mcp_screen_open_follows_a_new_app_list) {
    // The shell offers the screens again when the app table changes.
    boot();
    mcp::addScreenTool({{"clock", "时钟, Clock", {}}, {"example.counter", "计数器, Counter", {}}}, 0, [](auto&, auto&) {});
    CHECK_EQ(text(call("self.screen.open", Json::object().set("app", "example.counter"))), std::string("Opened"));
    offerScreens({});
    CHECK_EQ(errorCode(call("self.screen.open", Json::object().set("app", "example.counter"))), -32602);
    int screenTools = 0;
    const Json listed = mcp::handle(request(1, "tools/list"));
    for (const Json& tool : listed["result"]["tools"].items()) {
        screenTools += tool["name"].asString() == "self.screen.open";
    }
    CHECK_EQ(screenTools, 1);
}

TEST(mcp_screen_open_offers_the_apps_and_routes_it_is_given) {
    boot();
    std::vector<std::pair<std::string, std::string>> opened;
    offerScreens([&](const std::string& app, const std::string& route) { opened.emplace_back(app, route); });
    // The app grid, StandBy and the Home app are told apart (the app's id is "home").
    const std::pair<const char*, const char*> screens[] = {{"home_screen", ""}, {"standby", "standby"}, {"smart_home", "home"}};
    for (const auto& [name, app] : screens) {
        CHECK_EQ(text(call("self.screen.open", Json::object().set("app", name))), std::string("Opened"));
    }
    CHECK_EQ(errorCode(call("self.screen.open", Json::object().set("app", "home"))), -32602);
    // The description names each app and its pages, from the same list as the schema.
    std::string description;
    const Json listed = mcp::handle(request(1, "tools/list"));
    for (const Json& tool : listed["result"]["tools"].items()) {
        if (tool["name"].asString() == "self.screen.open") description = tool["description"].asString();
    }
    CHECK(description.find("weather (天气, Weather)") != std::string::npos);
    CHECK(description.find("page opens part of an app: timer, alarm in clock; wifi, weather in settings.") !=
          std::string::npos);
    // Pages go to the app as its route; a page of another app is refused.
    const std::pair<const char*, const char*> pages[] = {{"clock", "timer"}, {"settings", "weather"}};
    for (const auto& [app, page] : pages) {
        CHECK_EQ(text(call("self.screen.open", Json::object().set("app", app).set("page", page))), std::string("Opened"));
    }
    CHECK_EQ(text(call("self.screen.open", Json::object().set("app", "weather").set("page", "timer"))),
             std::string("!weather has no page timer"));
    sys::runPending();
    const std::vector<std::pair<std::string, std::string>> expected = {
        {"", ""}, {"standby", ""}, {"home", ""}, {"clock", "timer"}, {"settings", "weather"}};
    CHECK(opened == expected);
    offerScreens({});
}

TEST(mcp_set_appearance_writes_the_setting) {
    boot();
    const std::pair<const char*, int> modes[] = {{"dark", 1}, {"auto", 2}, {"light", 0}};
    for (const auto& [mode, value] : modes) {
        CHECK(text(call("self.display.set_appearance", Json::object().set("mode", mode)))[0] != '!');
        CHECK_EQ(svc::settings::getInt(svc::settings::key::kAppearance), value);
    }
}

TEST(mcp_weather_reports_missing_data) {
    boot();
    CHECK_EQ(text(call("self.weather.get")), std::string("!No weather data yet"));
}

namespace {

std::string fixture(const std::string& name) {
    std::string here = __FILE__;
    std::ifstream file(here.substr(0, here.rfind('/')) + "/../fixtures/" + name);
    CHECK(file.good());
    std::stringstream text;
    text << file.rdbuf();
    return text.str();
}

// AMap answers the key "good" with the 科兴 tips and finds nothing otherwise;
// Open-Meteo finds nothing; the key "down" gets no answer. Joins Wi-Fi.
void servePlaces() {
    host::setHttpHandler([](const hal::http::Request& request) {
        auto has = [&](const char* part) { return request.url.find(part) != std::string::npos; };
        hal::http::Response response;
        response.status = 200;
        if (has("key=down")) response.status = 503;
        else if (has("inputtips")) response.body = fixture(has("key=good") ? "amap_tips_kexing.json" : "amap_tips_none.json");
        else if (has("geocoding-api")) response.body = fixture("geocoding_none.json");
        else response.status = 503;
        return response;
    });
    host::setNetworks({{"Home", "", -55}});
    svc::network::join("Home", "");
    run(3000);
}

}  // namespace

TEST(mcp_weather_set_location_searches_and_uses_the_chosen_place) {
    boot();
    servePlaces();
    namespace key = svc::settings::key;
    svc::settings::setString(key::kAmapKey, "good");
    const Json reply = Json::parse(text(call("self.weather.set_location",
                                             Json::object().set("place", "南山科兴科技园"))));
    CHECK_EQ(reply["place"].asString(), std::string("南山科兴科学园"));
    CHECK_EQ(reply["region"].asString(), std::string("广东省深圳市南山区"));
    CHECK_EQ(reply["other_results"].size(), 9u);
    CHECK_EQ(reply["other_results"][0]["choice"].asInt(), 2);
    CHECK(svc::settings::getBool(key::kWeatherAuto));  // posted to the UI thread
    sys::runPending();
    CHECK(!svc::settings::getBool(key::kWeatherAuto));
    CHECK_EQ(svc::settings::getString(key::kWeatherCity), std::string("南山科兴科学园"));
    CHECK_EQ(svc::settings::getString(key::kWeatherLat), std::string("22.5483"));

    // Another of the results, then back to the network's location.
    call("self.weather.set_location", Json::object().set("place", "南山科兴科技园").set("choice", 3));
    sys::runPending();
    CHECK_EQ(svc::settings::getString(key::kWeatherCity), std::string("科兴科学园A1栋"));
    CHECK(text(call("self.weather.set_location", Json::object().set("automatic", true)))[0] != '!');
    sys::runPending();
    CHECK(svc::settings::getBool(key::kWeatherAuto));
}

TEST(mcp_weather_set_location_says_why_it_failed) {
    boot();
    servePlaces();
    namespace key = svc::settings::key;
    const Json place = Json::object().set("place", "科兴科技园");
    CHECK(text(call("self.weather.set_location", Json::object()))[0] == '!');
    CHECK(text(call("self.weather.set_location", place)).starts_with("!No place found"));
    svc::settings::setString(key::kAmapKey, "other");
    CHECK(text(call("self.weather.set_location", place)).starts_with("!No place found"));
    svc::settings::setString(key::kAmapKey, "down");
    CHECK(text(call("self.weather.set_location", place)).find(svc::weather::searchFailureHint()) != std::string::npos);
    svc::settings::setString(key::kAmapKey, "good");
    CHECK(text(call("self.weather.set_location", Json::object().set("place", "科兴").set("choice", 10)))[0] != '!');
    sys::runPending();
    CHECK(!svc::settings::getBool(key::kWeatherAuto));
}

TEST(mcp_screen_open_says_how_many_apps_it_leaves_out) {
    boot();
    auto description = [] {
        const Json listed = mcp::handle(request(1, "tools/list"));
        for (const Json& tool : listed["result"]["tools"].items()) {
            if (tool["name"].asString() == "self.screen.open") return tool["description"].asString();
        }
        return std::string();
    };
    mcp::addScreenTool({{"clock", "时钟, Clock", {}}}, 0, [](auto&, auto&) {});
    CHECK(description().find("not listed") == std::string::npos);
    mcp::addScreenTool({{"clock", "时钟, Clock", {}}}, 3, [](auto&, auto&) {});
    CHECK(description().find("Installed apps not listed here: 3;") != std::string::npos);
    offerScreens({});
}
