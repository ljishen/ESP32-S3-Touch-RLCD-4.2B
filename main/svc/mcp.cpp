#include "svc/mcp.h"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <mutex>
#include <vector>

#include "core/app_manifest.h"
#include "hal/device.h"
#include "svc/alarms.h"
#include "svc/audio.h"
#include "svc/battery.h"
#include "svc/climate.h"
#include "svc/clock.h"
#include "svc/network.h"
#include "svc/settings.h"
#include "svc/store.h"
#include "svc/update.h"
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
// self.screen.open: what it offers, and how it opens a screen.
struct Screen {
    std::string name;  // what the model passes
    std::string app;   // what the shell opens
    std::vector<std::string> pages;
};
std::vector<Screen> gScreens;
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

Json answer(const Json& id, const Result& result) {
    Json content = Json::array();
    content.push(Json::object().set("type", "text").set("text", result.text));
    return reply(id, "result", Json::object().set("content", content).set("isError", result.isError));
}

Json callTool(const Json& id, const Json& params, bool* endsConversation, std::function<void(Json)> later) {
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
    if (!result.transfer) return answer(id, result);
    if (!later) return answer(id, result.transfer());
    sys::transfer([id, run = result.transfer, later = std::move(later)] { later(answer(id, run())); });
    return {};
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
    // As the screen shows them: a float's own digits would read 23.399999.
    auto tenths = [&](float value) { return air.valid ? Json(std::round(static_cast<double>(value) * 10) / 10) : Json(); };
    out.set("temperature_c", tenths(air.temperatureC)).set("humidity_percent", tenths(air.humidityPercent));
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

Result screenOpen(const Json& args) {
    const std::string& name = args["app"].asString();
    const std::string& page = args["page"].asString();
    Screen screen;
    std::function<void(const std::string&, const std::string&)> open;
    {
        std::lock_guard lock(gMutex);
        const auto it = std::find_if(gScreens.begin(), gScreens.end(), [&](const Screen& s) { return s.name == name; });
        if (it == gScreens.end()) return {"Unknown screen: " + name, true};
        screen = *it;
        open = gOpenApp;
    }
    if (!page.empty() && std::find(screen.pages.begin(), screen.pages.end(), page) == screen.pages.end()) {
        return {name + " has no page " + page, true};
    }
    if (!open) return {"The screen is not available", true};
    sys::post([open, app = screen.app, page] { open(app, page); });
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

// Searches as Settings > Weather does, and uses the result the model picked.
Result searchAndChoose(const std::string& query, size_t choice) {
    std::vector<weather::Place> places;
    if (!weather::findPlaces(query, places)) return {std::string("The search failed: ") + weather::searchFailureHint(), true};
    if (places.empty()) {
        return {"No place found for " + query + ". Try a shorter or more general name: the district or the city.", true};
    }
    if (choice > places.size()) return {"There are only " + std::to_string(places.size()) + " results", true};
    const weather::Place place = places[choice - 1];
    sys::post([place] { weather::choose(place); });
    Json others = Json::array();
    for (size_t i = 0; i < places.size(); ++i) {
        if (i + 1 == choice) continue;
        others.push(Json::object().set("choice", static_cast<int>(i + 1)).set("name", places[i].name)
                        .set("region", places[i].admin1));
    }
    return {Json::object().set("place", place.name).set("region", place.admin1).set("other_results", others).dump()};
}

Result weatherSetLocation(const Json& args) {
    if (args["automatic"].asBool()) {
        sys::post([] { weather::useAutomatic(); });
        return {"The weather now follows the device's network location"};
    }
    const std::string& query = args["place"].asString();
    if (query.empty()) return {"Give place, or automatic true", true};
    // One transfer at a time: behind a software download the answer would come minutes later.
    if (update::snapshot().state == update::State::Downloading) {
        return {"A software update is downloading: try again once it has finished", true};
    }
    const size_t choice = static_cast<size_t>(args["choice"].asInt(1));
    return {.text = "", .transfer = [query, choice] { return searchAndChoose(query, choice); }};
}

// The Store app's three actions. An operation runs on a worker after the
// reply; the Store app shows how it goes.
const store::Installed* storeInstalled(const store::Snapshot& s, const std::string& id) {
    const auto it = std::find_if(s.installed.begin(), s.installed.end(), [&](const store::Installed& a) { return a.id == id; });
    return it == s.installed.end() ? nullptr : &*it;
}

// store::kCategories, as a tool description names them.
std::string storeCategories() {
    std::string names;
    for (std::string_view name : store::kCategories) names += (names.empty() ? "" : ", ") + std::string(name);
    return names;
}

// A reply bounded however large the catalog (kMaxCatalogApps).
constexpr size_t kStoreListPage = 20;

Result storeList(const Json& args) {
    store::Snapshot s = store::snapshot();
    std::string lastTry;
    bool started = false;
    if (!s.haveCatalog && s.phase == store::Phase::Idle) {
        if (s.failure != store::Failure::None && s.lastId.empty()) lastTry = store::failureName(s.failure);
        started = store::refresh();
        s = store::snapshot();  // the host refreshes inline
    }
    if (!s.haveCatalog && !started && s.phase != store::Phase::Checking) return {"The store is busy: call again in a few seconds", true};
    if (!s.haveCatalog) {
        return {"The store's list is being fetched: call again in a few seconds" +
                    (lastTry.empty() ? "" : " (the last try failed: " + lastTry + ")"),
                true};
    }
    Json apps = Json::array();
    const size_t from = std::min(static_cast<size_t>(args["from"].asInt(0)), s.catalog.apps.size());
    const size_t to = std::min(from + kStoreListPage, s.catalog.apps.size());
    for (size_t i = from; i < to; ++i) {
        const store::Listing& listing = s.catalog.apps[i];
        const store::Installed* have = storeInstalled(s, listing.id);
        Json app = Json::object();
        app.set("id", listing.id).set("name_zh", listing.nameZh).set("name_en", listing.nameEn)
            .set("version", listing.version).set("installed_version", have != nullptr ? Json(have->version) : Json());
        if (!listing.subtitleEn.empty()) app.set("subtitle_zh", listing.subtitleZh).set("subtitle_en", listing.subtitleEn);
        if (listing.category >= 0) app.set("category", std::string(store::kCategories[listing.category]));
        if (listing.api > core::kAppApiLevel) app.set("needs_newer_system", true);
        apps.push(app);
    }
    Json others = Json::array();
    for (const store::Installed& app : s.installed) {
        if (s.catalog.find(app.id) == nullptr) others.push(Json::object().set("id", app.id).set("version", app.version));
    }
    Json out = Json::object();
    out.set("apps", apps).set("installed_not_in_store", others);
    if (to < s.catalog.apps.size()) out.set("more_from", static_cast<int>(to));
    if (s.phase != store::Phase::Idle && !s.busyId.empty()) out.set("busy_with", s.busyId);
    return {out.dump()};
}

Result storeInstall(const Json& args) {
    const std::string& id = args["id"].asString();
    const store::Snapshot s = store::snapshot();
    if (!s.haveCatalog) return {"Call self.store.list first", true};
    const store::Listing* listing = s.catalog.find(id);
    if (listing == nullptr) return {"The store has no app " + id, true};
    if (listing->api > core::kAppApiLevel) return {"It needs a newer system version", true};
    const store::Installed* have = storeInstalled(s, id);
    if (have != nullptr && have->version == listing->version) return {"Version " + have->version + " is installed already"};
    if (!store::install(id)) return {"The store is busy: try again once it has finished", true};
    if (have != nullptr) {
        return {"Updating " + listing->nameEn + " to " + listing->version +
                " in the background; the Store app shows its progress"};
    }
    return {"Installing " + listing->nameEn + " " + listing->version +
            " in the background; it appears on the home screen when done, and the Store app shows its progress"};
}

Result storeRemove(const Json& args) {
    const std::string& id = args["id"].asString();
    if (storeInstalled(store::snapshot(), id) == nullptr) return {"No app " + id + " installed from the store", true};
    if (!store::remove(id)) return {"The store is busy: try again once it has finished", true};
    return {"Removing " + id};
}

Result storeShow(const Json& args) {
    const std::string& id = args["id"].asString();
    const store::Snapshot s = store::snapshot();
    if (!s.haveCatalog) return {"Call self.store.list first", true};
    const store::Listing* listing = s.catalog.find(id);
    if (listing == nullptr && storeInstalled(s, id) == nullptr) return {"The store has no app " + id, true};
    std::function<void(const std::string&, const std::string&)> open;
    {
        std::lock_guard lock(gMutex);
        open = gOpenApp;
    }
    if (!open) return {"The screen is not available", true};
    std::string route = store::kAppPageRoute + id;
    // What the page will do with the preview, as far as the catalog tells: the
    // screenshots are listed in details.json, which the page fetches once open.
    std::string reply = "Opened";
    if (args["preview"].isBool() && args["preview"].asBool()) {
        if (listing == nullptr || listing->details.size == 0) {
            reply = "Opened the app's page: it has no screenshots";
        } else {
            route += store::kPreviewRoute;
            reply = "Opened the app's page: its screenshots follow once they have loaded, if it has any";
        }
    }
    sys::post([open, route = std::move(route)] { open("store", route); });
    return {reply};
}

}  // namespace

void add(Tool tool) {
    std::lock_guard lock(gMutex);
    std::erase_if(gTools, [&](const Tool& t) { return t.name == tool.name; });
    gTools.push_back(std::move(tool));
}

void addScreenTool(std::vector<App> apps, size_t unlisted,
                   std::function<void(const std::string& app, const std::string& route)> open) {
    // The names say what the user sees: the Home app's id would be read as the app grid.
    std::vector<Screen> screens = {{"home_screen", "", {}}, {"standby", "standby", {}}};
    std::string names, pagesByApp;
    Json pages = Json::array();
    for (App& app : apps) {
        std::string name = app.id == "home" ? "smart_home" : app.id;
        const bool taken = std::any_of(screens.begin(), screens.end(), [&](const Screen& s) { return s.name == name; });
        if (taken) continue;
        names += (names.empty() ? "" : ", ") + name + " (" + app.name + ")";
        std::string list;
        for (const std::string& page : app.routes) {
            if (std::none_of(pages.items().begin(), pages.items().end(),
                             [&](const Json& p) { return p.asString() == page; })) {
                pages.push(page);
            }
            list += (list.empty() ? "" : ", ") + page;
        }
        if (!list.empty()) pagesByApp += (pagesByApp.empty() ? "" : "; ") + list + " in " + name;
        screens.push_back({std::move(name), std::move(app.id), std::move(app.routes)});
    }
    Json screenNames = Json::array();
    for (const Screen& screen : screens) screenNames.push(screen.name);
    {
        std::lock_guard lock(gMutex);
        gScreens = std::move(screens);
        gOpenApp = std::move(open);
    }
    add({"self.screen.open",
         "Show a screen on the device. home_screen is the grid of app icons (主屏幕, 桌面), standby the clock "
         "shown when the device is locked (待机, 锁屏). Apps: " + names + "; smart_home shows the indoor "
         "temperature and humidity." + (pagesByApp.empty() ? "" : " page opens part of an app: " + pagesByApp + ".") +
             (unlisted == 0 ? ""
                            : " Installed apps not listed here: " + std::to_string(unlisted) +
                                  "; the user opens them from home_screen."),
         pages.size() == 0 ? schema({{"app", Json::object().set("type", "string").set("enum", screenNames)}}, {"app"})
                           : schema({{"app", Json::object().set("type", "string").set("enum", screenNames)},
                                     {"page", Json::object().set("type", "string").set("enum", pages)}},
                                    {"app"}),
         screenOpen});
}

// Every key in svc/settings.h is named here: what changes it, or why the assistant
// does not, so that a new setting is a decision about the assistant too
// (tools/review.sh, guard assistant-settings, reads this list only):
// - Changed by a tool: key::kVolume (set_volume), key::kAppearance (set_appearance),
//   key::kLastStation (music.control), key::kWeatherAuto, key::kWeatherCity,
//   key::kWeatherLat, key::kWeatherLon (weather.set_location).
// - key::kSetupDone: first-run state, not a setting.
// - key::kWifiEnabled, key::kAssistantEnabled: the conversation needs both.
// - key::kAmapKey: a secret, typed on the device.
// - Not offered yet, changed on the device only: key::kLanguage, key::kAutoLockSec,
//   key::kStandbyPage, key::kStandbyFace, key::kStandbyPhoto, key::kTime24h, key::kTimeAuto,
//   key::kTimeZone, key::kFahrenheit, key::kTouchSounds, key::kHourlyChime, key::kDoNotDisturb,
//   key::kDndScheduled, key::kDndFromMin, key::kDndToMin, key::kLowPower, key::kWakeWord.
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
    add({"self.display.set_appearance", "Switch the display between light, dark and automatic (dark at night).",
         schema({{"mode", oneOf({"light", "dark", "auto"})}}, {"mode"}), setAppearance});
    add({"self.weather.get", "Get the current weather and today's forecast for the device's location.",
         schema(), weatherGet});
    add({"self.weather.set_location",
         "Set where the weather is for. place is searched for as the user said it (an address, estate or "
         "district in China, or a city); choice picks another of the results, numbered from 1. automatic "
         "true follows the device's network location instead. Tell the user the place set; when it may not "
         "be what they meant, name the other results.",
         schema({{"place", Json::object().set("type", "string")},
                 {"choice", integer(1, 10)},
                 {"automatic", Json::object().set("type", "boolean")}}),
         weatherSetLocation});
    add({"self.store.list",
         "List the apps in the app store (商店): each with its id, names, a one-line subtitle and its category "
         "(one of " + storeCategories() + ") when it has them, "
         "version and the installed version (null when not installed), then the apps installed from it that it no longer lists. It lists "
         "up to " + std::to_string(kStoreListPage) + " apps; when there are more, more_from is the from that lists the next ones.",
         schema({{"from", integer(0, static_cast<int>(store::kMaxCatalogApps))}}), storeList});
    add({"self.store.show",
         "Show an app's page in the store app, by its id from self.store.list; with preview, its screenshots "
         "full screen, when it has any.",
         schema({{"id", Json::object().set("type", "string")}, {"preview", Json::object().set("type", "boolean")}},
                {"id"}),
         storeShow});
    add({"self.store.install",
         "Install an app from the store, or update it to the store's version, by its id from self.store.list.",
         schema({{"id", Json::object().set("type", "string")}}, {"id"}), storeInstall});
    add({"self.store.remove",
         "Remove an app installed from the store, with the data it saved. Remove only the app the user named, "
         "and ask first when it is unclear which.",
         schema({{"id", Json::object().set("type", "string")}}, {"id"}), storeRemove});
}

Json handle(const Json& request, bool* endsConversation, std::function<void(Json)> later) {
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
    if (method == "tools/call") return callTool(id, request["params"], endsConversation, std::move(later));
    return failure(id, kNotFound, "Method not implemented");
}

}  // namespace svc::mcp
