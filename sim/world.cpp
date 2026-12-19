#include "world.h"

#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>

#include "core/datetime.h"
#include "core/json.h"
#include "core/sha256.h"
#include "hal/storage.h"
#include "hal/hal.h"
#include "platform/host/host.h"
#include "svc/store.h"
#include "sys/app.h"
#include "sys/console.h"
#include "ui/controls/alert.h"

namespace world {

namespace {

// When the recorded forecast was taken (2026-12-08 21:00 in Shenzhen), plus 41 minutes.
constexpr int64_t kNow = 1796734800 + 41 * 60;

std::string gFixtures;
bool gUnbound = false;
// The release server: nothing published until the console command `release`.
constexpr const char* kImageUrl = "https://updates.example/firmware.bin";
std::string gManifest;
std::string gImage;
bool gInternetDown = false;

std::string fixture(const char* name) {
    std::ifstream file(gFixtures + "/" + name);
    std::stringstream text;
    text << file.rdbuf();
    return text.str();
}

hal::http::Response serve(const hal::http::Request& request) {
    const std::string& url = request.url;
    auto has = [&](const char* part) { return url.find(part) != std::string::npos; };
    hal::http::Response response;
    if (gInternetDown) return response;  // status 0: Wi-Fi is up, nothing beyond it answers
    response.status = 200;
    if (has("air-quality-api.open-meteo.com")) {
        response.body = fixture("openmeteo_air.json");
    } else if (has("geocoding-api.open-meteo.com")) {
        // A search for "paris" or for nonsense ("zz...") has its own recorded reply.
        response.body = fixture(has("name=paris") ? "geocoding_paris_en.json"
                                : has("name=zz")  ? "geocoding_none.json"
                                                  : "geocoding_shenzhen_zh.json");
    } else if (has("api.open-meteo.com")) {
        response.body = fixture("openmeteo_forecast.json");
    } else if (has("uapis.cn")) {
        response.body = fixture("ip_uapis.json");
    } else if (has("ipapi.co")) {
        response.body = fixture("ip_ipapi.json");
    } else if (url.starts_with(svc::store::kReleaseUrl)) {
        // The store's release: the signed catalog and the package the unit tests use.
        std::string name = url.substr(std::strlen(svc::store::kReleaseUrl));
        response.body = fixture(("store/" + std::string(name.starts_with("catalog.") ? "" : "files/") + name).c_str());
        if (response.body.empty()) response.status = 404;
    } else if (has("github.com")) {
        response.body = gManifest;  // empty: 404, no release published
    } else if (url == kImageUrl) {
        response.body = gImage;
    } else {
        // The assistant's activation request.
        core::Json ws = core::Json::object();
        ws.set("url", "wss://voice.example/xiaozhi/v1/").set("token", "sim").set("version", 1);
        core::Json reply = core::Json::object();
        reply.set("websocket", ws);
        if (gUnbound) {
            core::Json activation = core::Json::object();
            activation.set("code", "135790").set("challenge", "sim");
            reply.set("activation", activation);
        }
        response.body = reply.dump();
    }
    if (response.body.empty() && response.status == 200) response.status = 404;
    return response;
}

void push(const core::Json& message) {
    host::pushIncoming({false, message.dump()});
}

void cmdVoice(const sys::console::Args& args, sys::console::Writer& out) {
    std::string what = args.size() > 1 ? std::string(args[1]) : "";
    std::string text;
    for (size_t i = 2; i < args.size(); ++i) text += (i > 2 ? " " : "") + std::string(args[i]);
    core::Json m = core::Json::object();
    if (what == "hello") {
        m.set("type", "hello").set("transport", "websocket").set("session_id", "sim")
            .set("audio_params", core::Json::object().set("sample_rate", 24000));
    } else if (what == "heard") {
        m.set("type", "stt").set("text", text);
    } else if (what == "say") {
        m.set("type", "tts").set("state", "sentence_start").set("text", text);
    } else if (what == "stop") {
        m.set("type", "tts").set("state", "stop");
    } else if (what == "wake") {
        host::triggerWakeWord();
        out.line("OK 100");
        return;
    } else if (what == "end") {
        host::closeWsFromPeer();
        out.line("OK 100");
        return;
    } else {
        out.line("ERR usage: voice wake | hello | heard TEXT | say TEXT | stop | end");
        return;
    }
    push(m);
    out.line("OK 100");
}

// The shell services an app calls (sys/app.h), for the shell's tests, which run
// without real apps.
void cmdApp(const sys::console::Args& args, sys::console::Writer& out) {
    std::string what = args.size() > 1 ? std::string(args[1]) : "";
    if (what == "alert") {
        ui::Alert::show("Alert", "Presented by the app.", {}, &sys::modals());
    } else if (what == "chrome" && args.size() == 3) {
        sys::setChromeHidden(args[2] == "hidden");
    } else {
        out.line("ERR usage: app alert | chrome hidden|shown");
        return;
    }
    out.line("OK");
}

void cmdBattery(const sys::console::Args& args, sys::console::Writer& out) {
    int millivolts = 0;
    if (args.size() != 2 || !sys::console::parseInt(args[1], millivolts)) {
        out.line("ERR usage: battery MILLIVOLTS");
        return;
    }
    host::setBatteryMillivolts(millivolts);
    out.line("OK");
}

// room T H | room off: what the climate sensor reads from now on (off = read errors).
void cmdRoom(const sys::console::Args& args, sys::console::Writer& out) {
    if (args.size() == 2 && args[1] == "off") {
        host::setClimate(0, 0, false);
    } else if (args.size() == 3) {
        host::setClimate(std::strtof(std::string(args[1]).c_str(), nullptr),
                         std::strtof(std::string(args[2]).c_str(), nullptr));
    } else {
        out.line("ERR usage: room TEMPERATURE_C HUMIDITY_PERCENT | room off");
        return;
    }
    out.line("OK");
}

// `release VERSION`: publishes a firmware image of that version for svc::update to find.
void cmdRelease(const sys::console::Args& args, sys::console::Writer& out) {
    if (args.size() != 2) {
        out.line("ERR usage: release VERSION");
        return;
    }
    std::string version(args[1]);
    gImage = std::string(200'000, 'F') + version;
    core::Sha256 sha;
    sha.update(gImage.data(), gImage.size());
    gManifest = core::Json::object()
                    .set("version", version)
                    .set("url", kImageUrl)
                    .set("size", static_cast<int64_t>(gImage.size()))
                    .set("sha256", sha.finishHex())
                    .set("notes", "Bug fixes and improvements.")
                    .dump();
    host::setOtaImageVersion(version);
    out.line("OK");
}

// `internet down|up`: whether HTTP requests are answered while Wi-Fi stays connected.
void cmdInternet(const sys::console::Args& args, sys::console::Writer& out) {
    if (args.size() != 2 || (args[1] != "down" && args[1] != "up")) {
        out.line("ERR usage: internet down|up");
        return;
    }
    gInternetDown = args[1] == "down";
    out.line("OK");
}

// `workers hold|release`: background jobs wait, as behind busy worker threads,
// until released; then they run in the order they came.
void cmdWorkers(const sys::console::Args& args, sys::console::Writer& out) {
    if (args.size() != 2 || (args[1] != "hold" && args[1] != "release")) {
        out.line("ERR usage: workers hold|release");
        return;
    }
    // Still held while they run, so what they post queues behind them.
    host::holdWorkers(true);
    if (args[1] == "release") {
        while (host::heldWorkers() > 0) host::runHeldWorker();
        host::holdWorkers(false);
    }
    out.line("OK");
}

// `media duration MS | loading MS | fail [TEXT]`: the fake player's file length, how
// long a source buffers before it plays, and a failure of what is playing now.
// `card in|out`: the microSD card (noticed at the audio service's next poll).
void cmdMedia(const sys::console::Args& args, sys::console::Writer& out) {
    std::string what = args.size() > 1 ? std::string(args[1]) : "";
    int ms = 0;
    bool number = args.size() == 3 && sys::console::parseInt(args[2], ms) && ms >= 0;
    if (what == "duration" && number) {
        host::setMediaDuration(static_cast<uint32_t>(ms));
    } else if (what == "loading" && number) {
        host::setMediaLoadDelay(static_cast<uint32_t>(ms));
    } else if (what == "fail") {
        std::string error;
        for (size_t i = 2; i < args.size(); ++i) error += (i > 2 ? " " : "") + std::string(args[i]);
        host::failMedia(error);
    } else {
        out.line("ERR usage: media duration MS | loading MS | fail [TEXT]");
        return;
    }
    out.line("OK");
}

void cmdCard(const sys::console::Args& args, sys::console::Writer& out) {
    if (args.size() != 2 || (args[1] != "in" && args[1] != "out")) {
        out.line("ERR usage: card in|out");
        return;
    }
    host::setSdPresent(args[1] == "in");
    out.line("OK");
}

}  // namespace

void install(const Options& options) {
    gFixtures = options.fixtures;
    gUnbound = options.unbound;
    host::setWallClock(kNow);
    host::setRtc(kNow, true);
    host::setBatteryMillivolts(3950);
    host::setClimate(23.4f, 46.0f);
    host::setNetworks({{"Home", "secret12", -48}, {"Cafe Guest", "", -67}, {"Office-5G", "password1", -74}});
    host::setHttpHandler(serve);
    host::setWsPeer({[](const std::string&, const hal::http::Headers&) { return true; }, [](const hal::ws::Message&) {}});
    if (options.fresh) return;

    hal::kv::setInt("settings", "setup_done", 1);
    for (const auto& [key, value] : options.settings) hal::kv::setInt("settings", key.c_str(), value);
    hal::kv::setString("wifi", "known", R"([{"ssid":"Home","password":"secret12"}])");
    if (!options.unbound) {
        hal::kv::setString("xiaozhi", "ws_url", "wss://voice.example/xiaozhi/v1/");
        hal::kv::setString("xiaozhi", "ws_token", "sim");
        hal::kv::setInt("xiaozhi", "ws_ver", 1);
        hal::kv::setInt("xiaozhi", "bound_v1", 1);
        hal::kv::setString("xiaozhi", "client_id", "11111111-2222-4333-8444-555555555555");
    }
}

void registerCommands() {
    sys::console::registerCommand("voice", cmdVoice);
    sys::console::registerCommand("media", cmdMedia);
    sys::console::registerCommand("card", cmdCard);
    sys::console::registerCommand("release", cmdRelease);
    sys::console::registerCommand("room", cmdRoom);
    sys::console::registerCommand("app", cmdApp);
    sys::console::registerCommand("battery", cmdBattery);
    sys::console::registerCommand("internet", cmdInternet);
    sys::console::registerCommand("workers", cmdWorkers);
}

}  // namespace world
