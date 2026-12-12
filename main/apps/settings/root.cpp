// The Settings root list, the deep link, and the debug console's view of the app.
#include <array>
#include <cstring>
#include <iterator>

#include "apps/settings/pages.h"
#include "apps/settings/settings_app.h"
#include "core/l10n.h"
#include "gfx/icons.h"
#include "svc/assistant.h"
#include "svc/audio.h"
#include "svc/battery.h"
#include "svc/clock.h"
#include "svc/network.h"
#include "svc/settings.h"
#include "svc/update.h"
#include "svc/weather.h"
#include "sys/console.h"

namespace app::settings {

namespace {

namespace icon = gfx::icon;
namespace key = svc::settings::key;

// The pages the root and General link to, by route.
struct Destination {
    const char* route;
    const char* parent;  // route of the page that links here, null for the root
    std::unique_ptr<ui::Screen> (*make)();
};
constexpr Destination kPages[] = {
    {"wifi", nullptr, makeWifi},
    {"sounds", nullptr, makeSounds},
    {"focus", nullptr, makeFocus},
    {"display", nullptr, makeDisplay},
    {"assistant", nullptr, makeAssistant},
    {"weather", nullptr, makeWeather},
    {"battery", nullptr, makeBattery},
    {"general", nullptr, makeGeneral},
    {"about", "general", makeAbout},
    {"software_update", "general", makeUpdate},
    {"date_time", "general", makeDateTime},
    {"language", "general", makeLanguage},
    {"storage", "general", makeStorage},
    {"reset", "general", makeReset},
};
constexpr auto kRoutes = [] {
    std::array<const char*, std::size(kPages)> names{};
    for (size_t i = 0; i < names.size(); ++i) names[i] = kPages[i].route;
    return names;
}();

const Destination* find(const char* route) {
    for (const Destination& page : kPages) {
        if (std::strcmp(page.route, route) == 0) return &page;
    }
    return nullptr;
}

class RootPage : public Page {
public:
    RootPage() : Page(L("设置", "Settings"), true) {}

    uint32_t stamp() const override {
        return svc::settings::version() + svc::network::version() + svc::battery::version() +
               svc::weather::version() + svc::update::version();
    }

    void build(ui::ListBuilder& b) override {
        auto net = svc::network::snapshot();
        std::string wifi = !net.enabled ? L("关闭", "Off")
                           : net.state == svc::network::State::Connected ? net.ssid : L("未连接", "Not Connected");
        b.section();
        b.row(link(&icon::wifi_20, L("无线局域网", "Wi-Fi"), wifi, "wifi"));

        bool quiet = svc::settings::getBool(key::kDoNotDisturb);
        const char* focus = quiet ? L("勿扰模式", "Do Not Disturb")
                                  : svc::settings::getBool(key::kDndScheduled) ? L("定时", "Scheduled") : "";
        int appearance = svc::settings::getInt(key::kAppearance);
        b.section();
        b.row(link(&icon::speaker_3_fill_20, L("声音", "Sounds"), "", "sounds"));
        b.row(link(&icon::moon_fill_20, L("专注模式", "Focus"), focus, "focus"));
        b.row(link(&icon::circle_lefthalf_fill_20, L("显示", "Display"),
                   appearance == 1 ? L("深色", "Dark") : appearance == 2 ? L("自动", "Automatic") : L("浅色", "Light"),
                   "display"));

        auto power = svc::battery::snapshot();
        b.section();
        b.row(link(&icon::mic_fill_20, L("语音助手", "Assistant"),
                   onOff(svc::settings::getBool(key::kAssistantEnabled)), "assistant"));
        b.row(link(&icon::cloud_sun_fill_20, L("天气", "Weather"), svc::weather::snapshot().place, "weather"));
        b.row(link(&icon::battery_100_20, L("电池", "Battery"),
                   power.valid ? std::to_string(power.percent) + "%" : "", "battery"));

        auto release = svc::update::snapshot();
        b.section();
        b.row(link(&icon::gear_alt_fill_20, L("通用", "General"),
                   release.available() ? L("有可用更新", "Update Available") : "", "general"));
    }
};

// --- Debug console ----------------------------------------------------------------

using sys::console::Args;
using sys::console::Writer;

std::string joined(const Args& args, size_t from) {
    std::string text;
    for (size_t i = from; i < args.size(); ++i) {
        if (!text.empty()) text += ' ';
        text += args[i];
    }
    return text;
}

// `srow TITLE` (or `srow #INDEX`) scrolls that row into view and answers with its
// centre, "OK at X Y", so a scenario can tap rows by name. `srows` lists the
// rows of the page on screen as "title=value|...".
void cmdRow(const Args& args, Writer& out) {
    Page* page = Page::current();
    std::string title = joined(args, 1);
    if (page == nullptr || title.empty()) {
        out.line("ERR usage: srow TITLE | #INDEX (with a Settings list on screen)");
        return;
    }
    page->layoutIfNeeded();
    ui::ListView& list = page->list();
    int index = -1;
    if (title[0] == '#') sys::console::parseInt(std::string_view(title).substr(1), index);
    for (size_t i = 0; i < list.rowCount(); ++i) {
        if (index >= 0 ? static_cast<int>(i) != index : list.row(i).title != title) continue;
        core::Rect frame = list.rowFrame(i);
        page->scroll().reveal(frame.y - 8, frame.h + 16, false);
        core::Point centre = list.toScreen({frame.midX(), frame.midY()});
        out.line("OK at " + std::to_string(centre.x) + " " + std::to_string(centre.y));
        return;
    }
    out.line("ERR no row titled " + title);
}

void cmdRows(const Args&, Writer& out) {
    Page* page = Page::current();
    if (page == nullptr) {
        out.line("ERR no Settings list on screen");
        return;
    }
    page->layoutIfNeeded();
    std::string text;
    ui::ListView& list = page->list();
    for (size_t i = 0; i < list.rowCount(); ++i) {
        const ui::Row& row = list.row(i);
        if (i > 0) text += '|';
        text += row.title + "=" + row.value;
        if (row.accessory.kind == ui::Accessory::Kind::Switch) text += row.accessory.on ? "[on]" : "[off]";
        if (row.accessory.kind == ui::Accessory::Kind::Checkmark && row.accessory.on) text += "[x]";
    }
    out.line("OK " + text);
}

void describe(sys::console::Fields& f) {
    static constexpr const char* kWifi[] = {"off", "disconnected", "connecting", "connected"};
    static constexpr const char* kUpdate[] = {"idle",        "checking",  "uptodate", "available",
                                              "downloading", "verifying", "ready",    "failed"};
    static constexpr const char* kAssistant[] = {"off",  "needs_network", "activating", "needs_binding", "idle",
                                                 "connecting", "listening", "thinking", "speaking", "error"};
    auto net = svc::network::snapshot();
    f.text("st_wifi", kWifi[static_cast<int>(net.state)]);
    f.text("st_ssid", net.ssid);
    f.number("st_known", static_cast<long long>(net.known.size()));
    f.text("st_update", kUpdate[static_cast<int>(svc::update::snapshot().state)]);
    auto assistant = svc::assistant::snapshot();
    f.text("st_assistant", kAssistant[static_cast<int>(assistant.state)]);
    f.text("st_code", assistant.code);
    auto weather = svc::weather::snapshot();
    f.text("st_place", weather.place);
    f.flag("st_wx_auto", weather.automatic);
    f.number("st_volume", svc::audio::volume());
    f.flag("st_low_power", svc::battery::lowPowerMode());
    f.text("st_local", core::isoDateTime(svc::clock::local()).substr(0, 16));
    f.text("st_language", core::language() == core::Language::English ? "en" : "zh");
    f.flag("st_page", Page::current() != nullptr);
}

void registerConsole() {
    static bool done = false;
    if (done) return;
    done = true;
    sys::console::registerCommand("srow", cmdRow);
    sys::console::registerCommand("srows", cmdRows);
    sys::console::addStateHook(describe);
}

}  // namespace

std::unique_ptr<ui::Screen> makeRoot() {
    registerConsole();
    return std::make_unique<RootPage>();
}

std::unique_ptr<ui::Screen> makePage(const char* route) {
    const Destination* page = find(route);
    return page != nullptr ? page->make() : nullptr;
}

std::span<const char* const> routes() {
    return kRoutes;
}

void openRoute(ui::NavStack& nav, const char* route) {
    const Destination* page = find(route);
    if (page == nullptr) return;
    // Resumed somewhere else in Settings: the link leads there from the root.
    nav.popToRoot(false);
    if (page->parent != nullptr) nav.push(find(page->parent)->make(), false);
    nav.push(page->make(), false);
}

std::string route(const ui::NavStack& nav) {
    return isLanguagePage(nav.top()) ? "language" : "";
}

}  // namespace app::settings
