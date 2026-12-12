#include "svc/mcp.h"

#include <algorithm>
#include <array>
#include <initializer_list>
#include <mutex>
#include <vector>

#include "hal/device.h"
#include "svc/alarms.h"
#include "svc/audio.h"
#include "svc/battery.h"
#include "svc/climate.h"
#include "svc/clock.h"
#include "svc/network.h"
#include "svc/settings.h"
#include "svc/weather.h"
#include "sys/runtime.h"

namespace svc::mcp {
namespace {

using core::Json;

// JSON-RPC error codes.
constexpr int kInvalidRequest = -32600;
constexpr int kNotFound = -32601;
constexpr int kInvalidParams = -32602;
constexpr int kInternalError = -32603;

std::mutex gMutex;
std::vector<Tool> gTools;
std::function<void(const std::string&, const std::string&)> gOpenApp;

Json reply(const Json& id, const char* member, Json value) {
    Json out = Json::object();
    out.set("jsonrpc", "2.0").set("id", id).set(member, std::move(value));
    return out;
}

Json failure(const Json& id, int code, std::string message) {
    return reply(id, "error", Json::object().set("code", code).set("message", std::move(message)));
}

// Checks arguments against the tool's schema: required members, basic types,
// integer ranges and enumerations. Returns what is wrong, or "" when valid.
std::string check(const Json& schema, const Json& arguments) {
    for (const Json& name : schema["required"].items()) {
        if (!arguments.has(name.asString())) return "Missing argument: " + name.asString();
    }
    for (const auto& [name, rule] : schema["properties"].members()) {
        if (!arguments.has(name)) continue;
        const Json& value = arguments[name];
        const std::string& type = rule["type"].asString();
        const bool integral = value.isNumber() && value.asDouble() == static_cast<double>(value.asInt());
        const bool typed = (type == "integer" && integral) || (type == "string" && value.isString()) ||
                           (type == "boolean" && value.isBool()) || (type == "array" && value.isArray());
        const bool inRange = type != "integer" ||
                             ((!rule.has("minimum") || value.asInt() >= rule["minimum"].asInt()) &&
                              (!rule.has("maximum") || value.asInt() <= rule["maximum"].asInt()));
        const auto& allowed = rule["enum"].items();
        const bool listed = allowed.empty() || std::any_of(allowed.begin(), allowed.end(), [&](const Json& option) {
                                return option.asString() == value.asString();
                            });
        if (!typed || !inRange || !listed) return "Invalid argument: " + name;
    }
    return "";
}

Json callTool(const Json& id, const Json& params, bool* endsConversation) {
    if (!params["name"].isString()) return failure(id, kInvalidParams, "Missing tool name");
    Tool tool;
    {
        std::lock_guard lock(gMutex);
        const auto it = std::find_if(gTools.begin(), gTools.end(),
                                     [&](const Tool& t) { return t.name == params["name"].asString(); });
        if (it == gTools.end()) return failure(id, kNotFound, "Unknown tool");
        tool = *it;
    }
    const Json& given = params["arguments"];
    if (!given.isNull() && !given.isObject()) return failure(id, kInvalidParams, "Arguments must be an object");
    const Json arguments = given.isObject() ? given : Json::object();
    const std::string problem = check(tool.inputSchema, arguments);
    if (!problem.empty()) return failure(id, kInvalidParams, problem);
    if (!tool.handler) return failure(id, kInternalError, "Tool has no handler");

    const Result result = tool.handler(arguments);
    if (endsConversation != nullptr) *endsConversation = result.endsConversation;
    Json content = Json::array();
    content.push(Json::object().set("type", "text").set("text", result.text));
    return reply(id, "result", Json::object().set("content", content).set("isError", result.isError));
}

// ---- Schemas ---------------------------------------------------------------

using Properties = std::initializer_list<std::pair<const char*, Json>>;

Json schema(Properties properties = {}, std::initializer_list<const char*> required = {}) {
    Json props = Json::object();
    for (const auto& [name, rule] : properties) props.set(name, rule);
    Json out = Json::object();
    out.set("type", "object").set("properties", props);
    if (required.size() != 0) {
        Json names = Json::array();
        for (const char* name : required) names.push(name);
        out.set("required", names);
    }
    return out;
}

Json integer(int minimum, int maximum) {
    return Json::object().set("type", "integer").set("minimum", minimum).set("maximum", maximum);
}

Json oneOf(std::initializer_list<const char*> options) {
    Json list = Json::array();
    for (const char* option : options) list.push(option);
    return Json::object().set("type", "string").set("enum", list);
}

constexpr const char* kWeekdays[] = {"mon", "tue", "wed", "thu", "fri", "sat", "sun"};

Json weekdayList(uint8_t mask) {
    Json days = Json::array();
    for (int i = 0; i < 7; ++i) {
        if ((mask >> i & 1) != 0) days.push(kWeekdays[i]);
    }
    return days;
}

// ---- Tools -----------------------------------------------------------------

Result deviceStatus(const Json&) {
    Json out = Json::object();
    const climate::Snapshot air = climate::snapshot();
    out.set("temperature_c", air.valid ? Json(static_cast<double>(air.temperatureC)) : Json());
    out.set("humidity_percent", air.valid ? Json(static_cast<double>(air.humidityPercent)) : Json());
    const battery::Snapshot power = battery::snapshot();
    out.set("battery_percent", power.valid ? Json(power.percent) : Json());
    out.set("charging", power.charging);
    out.set("volume_percent", audio::volume());
    const network::Snapshot net = network::snapshot();
    const bool online = net.state == network::State::Connected;
    out.set("wifi", Json::object().set("connected", online).set("ssid", online ? net.ssid : "").set("signal_bars", net.bars));
    out.set("local_time", clock::valid() ? Json(core::isoDateTime(clock::local())) : Json());
    return {out.dump()};
}

Result setVolume(const Json& args) {
    audio::setVolume(static_cast<int>(args["volume"].asInt()));
    return {Json::object().set("volume_percent", audio::volume()).dump()};
}

Result alarmAdd(const Json& args) {
    alarms::Alarm alarm;
    alarm.hour = static_cast<int>(args["hour"].asInt());
    alarm.minute = static_cast<int>(args["minute"].asInt());
    alarm.label = args["label"].asString();
    for (const Json& day : args["repeat"].items()) {
        const auto it = std::find(std::begin(kWeekdays), std::end(kWeekdays), day.asString());
        if (it == std::end(kWeekdays)) return {"Unknown weekday: " + day.asString(), true};
        alarm.repeat |= static_cast<uint8_t>(1 << (it - std::begin(kWeekdays)));
    }
    const int id = alarms::add(alarm);
    if (id == 0) return {"The alarm list is full", true};
    return {Json::object().set("id", id).dump()};
}

Result alarmList(const Json&) {
    Json list = Json::array();
    for (const alarms::Alarm& a : alarms::snapshot().alarms) {
        list.push(Json::object().set("id", a.id).set("hour", a.hour).set("minute", a.minute)
                      .set("repeat", weekdayList(a.repeat)).set("label", a.label).set("enabled", a.enabled));
    }
    return {list.dump()};
}

Result alarmRemove(const Json& args) {
    if (!alarms::remove(static_cast<int>(args["id"].asInt()))) return {"No alarm with that id", true};
    return {"Removed"};
}

Result timerStart(const Json& args) {
    alarms::timer::start(static_cast<uint32_t>(args["seconds"].asInt()));
    return {"Timer started"};
}

Result timerCancel(const Json&) {
    alarms::timer::cancel();
    return {"Timer cancelled"};
}

Result musicControl(const Json& args) {
    const std::string& action = args["action"].asString();
    if (action == "play") audio::play();
    else if (action == "pause") audio::pause();
    else if (action == "next") audio::next();
    else if (action == "previous") audio::previous();
    else {
        // The saved station may be past the end of a shorter list from an update.
        const int last = std::clamp(settings::getInt(settings::key::kLastStation), 0,
                                    static_cast<int>(audio::stations().size()) - 1);
        audio::playStation(static_cast<int>(args["station"].asInt(last)));
    }
    // Playback waits for the conversation to end, so report what is lined up.
    const audio::NowPlaying now = audio::snapshot();
    if (now.source == audio::Source::None) return {"There is nothing to play", true};
    return {Json::object().set("title", now.title).set("detail", now.subtitle).dump(), false, action != "pause"};
}

// What self.screen.open offers, and the app and route each one opens. The
// names say what the user sees: the Home app's id would be read as the app grid.
struct Screen {
    const char* name;
    const char* app;  // "" the app grid, "standby" StandBy
    std::array<const char*, 3> pages;  // routes, nullptr past the last
};
constexpr Screen kScreens[] = {
    {"home_screen", "", {}},
    {"standby", "standby", {}},
    {"clock", "clock", {"alarm", "stopwatch", "timer"}},
    {"calendar", "calendar", {}},
    {"weather", "weather", {}},
    {"photos", "photos", {}},
    {"music", "music", {"library", "radio"}},
    {"smart_home", "home", {}},
    {"calculator", "calculator", {}},
    {"settings", "settings", {"wifi", "language"}},
};

Result screenOpen(const Json& args) {
    const std::string& name = args["app"].asString();
    const std::string& page = args["page"].asString();
    const Screen* screen = std::find_if(std::begin(kScreens), std::end(kScreens),
                                        [&](const Screen& s) { return name == s.name; });
    if (screen == std::end(kScreens)) return {"Unknown screen: " + name, true};
    const bool known = std::any_of(screen->pages.begin(), screen->pages.end(),
                                   [&](const char* p) { return p != nullptr && page == p; });
    if (!page.empty() && !known) {
        return {name + " has no page " + page, true};
    }
    std::function<void(const std::string&, const std::string&)> open;
    {
        std::lock_guard lock(gMutex);
        open = gOpenApp;
    }
    if (!open) return {"The screen is not available", true};
    sys::post([open, app = std::string(screen->app), page] { open(app, page); });
    return {"Opened"};
}

Result setAppearance(const Json& args) {
    const std::string& mode = args["mode"].asString();
    settings::setInt(settings::key::kAppearance, mode == "light" ? 0 : mode == "dark" ? 1 : 2);
    return {"Appearance set to " + mode};
}

Result weatherGet(const Json&) {
    const weather::Snapshot w = weather::snapshot();
    if (!w.hasData) return {"No weather data yet", true};
    const weather::Current& now = w.forecast.current;
    const weather::Day& today = w.forecast.days[weather::dayAt(w.forecast, clock::now())];
    std::string text = w.place + ": " + weather::conditionName(now.condition) + ", " +
                       weather::formatTemperature(now.temperatureC) + ", feels like " +
                       weather::formatTemperature(now.apparentC) + ", humidity " +
                       std::to_string(now.humidityPercent) + "%. Today: " + weather::conditionName(today.condition) +
                       ", high " + weather::formatTemperature(today.maxC) + ", low " +
                       weather::formatTemperature(today.minC) + ", chance of precipitation " +
                       std::to_string(today.precipitationPercent) + "%.";
    if (w.air.valid) text += " Air quality: " + std::string(w.air.category()) + " (AQI " + std::to_string(w.air.usAqi) + ").";
    if (w.stale) text += " This forecast is more than three hours old.";
    return {text};
}

}  // namespace

void add(Tool tool) {
    std::lock_guard lock(gMutex);
    std::erase_if(gTools, [&](const Tool& t) { return t.name == tool.name; });
    gTools.push_back(std::move(tool));
}

void setOpenApp(std::function<void(const std::string& app, const std::string& route)> open) {
    std::lock_guard lock(gMutex);
    gOpenApp = std::move(open);
}

void addDeviceTools() {
    add({"self.get_device_status",
         "Get the device's indoor temperature and humidity, battery, speaker volume, Wi-Fi and local time.",
         schema(), deviceStatus});
    add({"self.audio_speaker.set_volume", "Set the speaker volume from 0 to 100 percent.",
         schema({{"volume", integer(0, 100)}}, {"volume"}), setVolume});
    add({"self.alarm.add",
         "Add an alarm at a 24-hour local time. Without repeat it rings once at the next occurrence; "
         "repeat lists the weekdays it rings on.",
         schema({{"hour", integer(0, 23)},
                 {"minute", integer(0, 59)},
                 {"label", Json::object().set("type", "string")},
                 {"repeat", Json::object().set("type", "array").set("items", oneOf({"mon", "tue", "wed", "thu", "fri", "sat", "sun"}))}},
                {"hour", "minute"}),
         alarmAdd});
    add({"self.alarm.list", "List the alarms with their ids.", schema(), alarmList});
    add({"self.alarm.remove",
         "Remove an alarm by the id from self.alarm.list. Remove only the alarms the user asked for; "
         "when it is unclear which, ask.",
         schema({{"id", integer(1, 1000000)}}, {"id"}), alarmRemove});
    add({"self.timer.start", "Start the countdown timer, replacing a running one.",
         schema({{"seconds", integer(1, static_cast<int>(alarms::kMaxTimerSeconds))}}, {"seconds"}), timerStart});
    add({"self.timer.cancel", "Cancel the countdown timer.", schema(), timerCancel});
    const std::vector<audio::Station> radio = audio::stations();
    std::string stations;
    for (size_t i = 0; i < radio.size(); ++i) stations += (i == 0 ? "" : ", ") + std::to_string(i) + " " + radio[i].name;
    add({"self.music.control",
         "Control music. play and pause act on the current song or station, next and previous move through it, "
         "play_radio starts a radio station (the last one when station is omitted). When an action other "
         "than pause succeeds, the conversation ends once the reply has been spoken, and the sound starts "
         "then. Stations: " + stations + ".",
         schema({{"action", oneOf({"play", "pause", "next", "previous", "play_radio"})},
                 {"station", integer(0, static_cast<int>(radio.size()) - 1)}},
                {"action"}),
         musicControl});
    // The schema and the description share kScreens; its pages are routes the apps
    // handle in openRoute (clock and music kRoutes, settings root.cpp).
    Json screens = Json::array(), pages = Json::array();
    std::string pagesByApp;
    for (const Screen& screen : kScreens) {
        screens.push(screen.name);
        std::string list;
        for (const char* page : screen.pages) {
            if (page == nullptr) continue;
            pages.push(page);
            list += (list.empty() ? "" : ", ") + std::string(page);
        }
        if (!list.empty()) pagesByApp += (pagesByApp.empty() ? "" : "; ") + list + " in " + screen.name;
    }
    add({"self.screen.open",
         "Show a screen on the device. home_screen is the grid of app icons (主屏幕, 桌面), standby the clock "
         "shown when the device is locked (待机, 锁屏), smart_home the app with the indoor temperature and humidity "
         "(家居). page opens part of an app: " + pagesByApp + ".",
         schema({{"app", Json::object().set("type", "string").set("enum", screens)},
                 {"page", Json::object().set("type", "string").set("enum", pages)}},
                {"app"}),
         screenOpen});
    add({"self.display.set_appearance", "Switch the display between light, dark and automatic (dark at night).",
         schema({{"mode", oneOf({"light", "dark", "auto"})}}, {"mode"}), setAppearance});
    add({"self.weather.get", "Get the current weather and today's forecast for the device's location.",
         schema(), weatherGet});
}

Json handle(const Json& request, bool* endsConversation) {
    if (endsConversation != nullptr) *endsConversation = false;
    const Json& id = request["id"];
    const std::string& method = request["method"].asString();
    // Notifications are never answered.
    if (method.starts_with("notifications") || !(id.isNumber() || id.isString())) return {};
    if (request["jsonrpc"].asString() != "2.0" || method.empty()) return failure(id, kInvalidRequest, "Invalid request");

    if (method == "initialize") {
        Json result = Json::object();
        result.set("protocolVersion", "2024-11-05")
            .set("capabilities", Json::object().set("tools", Json::object()))
            .set("serverInfo", Json::object().set("name", hal::sys::model()).set("version", hal::sys::version()));
        return reply(id, "result", result);
    }
    if (method == "tools/list") {
        Json tools = Json::array();
        std::lock_guard lock(gMutex);
        for (const Tool& tool : gTools) {
            tools.push(Json::object().set("name", tool.name).set("description", tool.description)
                           .set("inputSchema", tool.inputSchema));
        }
        return reply(id, "result", Json::object().set("tools", tools));
    }
    if (method == "tools/call") return callTool(id, request["params"], endsConversation);
    return failure(id, kNotFound, "Method not implemented");
}

}  // namespace svc::mcp
