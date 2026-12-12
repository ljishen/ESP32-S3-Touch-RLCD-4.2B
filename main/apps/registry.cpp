// The app table, sys::apps().
//
// An app lives in main/apps/<name>/ and provides
//   namespace app::<name> { std::unique_ptr<ui::Screen> makeRoot(); }
// (and optionally `void openRoute(ui::NavStack&, const char* route)` with its routes). To add one,
// include its header here and give it a row in makeTable().
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "apps/calculator/calculator_app.h"
#include "apps/calendar/calendar.h"
#include "apps/clock/clock_app.h"
#include "apps/home/home.h"
#include "apps/music/music_app.h"
#include "apps/photos/photos.h"
#include "apps/settings/settings_app.h"
#include "apps/weather/weather.h"
#include "core/l10n.h"
#include "gfx/icons.h"
#include "gfx/typography.h"
#include "svc/clock.h"
#include "svc/notify.h"
#include "sys/app.h"
#include "ui/metrics.h"

namespace app {

namespace {

std::vector<sys::AppInfo> gInstalled;

// Today's weekday and day number, in paper on the ink squircle like every other glyph.
void drawCalendarIcon(gfx::Canvas& c, core::Rect rect) {
    c.fillSquircle(rect);
    core::DateTime now = svc::clock::local();
    c.drawTextBox({rect.x, rect.y + 7, rect.w, 15}, core::weekdayShortName(now.weekday),
                  gfx::type::caption, gfx::Align::Center, gfx::kPaper);
    c.drawTextBox({rect.x, rect.y + 22, rect.w, 24}, std::to_string(now.day), gfx::type::title,
                  gfx::Align::Center, gfx::kPaper);
}

// A paper dial with ink hands showing the current time.
void drawClockIcon(gfx::Canvas& c, core::Rect rect) {
    c.fillSquircle(rect);
    float cx = rect.x + rect.w / 2.0f, cy = rect.y + rect.h / 2.0f;
    c.fillCircle(cx, cy, 20, gfx::kPaper);
    core::DateTime now = svc::clock::local();
    auto hand = [&](float turns, float length, float thickness) {
        float angle = turns * 6.2831853f;
        c.line(cx, cy, cx + std::sin(angle) * length, cy - std::cos(angle) * length, gfx::kInk, thickness);
    };
    hand((now.hour % 12 + now.minute / 60.0f) / 12.0f, 10, 3);
    hand(now.minute / 60.0f, 16, 2);
    c.fillCircle(cx, cy, 2.5f, gfx::kInk);
}

std::vector<sys::AppInfo> makeTable() {
    namespace icon = gfx::icon;
    std::vector<sys::AppInfo> table = {
        {"calendar", "日历", "Calendar", &icon::calendar_30, calendar::makeRoot, drawCalendarIcon, false},
        {"photos", "照片", "Photos", &icon::photo_fill_30, photos::makeRoot, nullptr, false},
        {"home", "家居", "Home", &icon::house_fill_30, home::makeRoot, nullptr, false},
        {"calculator", "计算器", "Calculator", &icon::plus_slash_minus_30, calculator::makeRoot, nullptr, false},
        {"clock", "时钟", "Clock", &icon::clock_fill_30, clock::makeRoot, drawClockIcon, true, clock::openRoute,
         clock::route, clock::kRoutes},
        {"weather", "天气", "Weather", &icon::cloud_sun_fill_30, weather::makeRoot, nullptr, true},
        {"music", "音乐", "Music", &icon::music_note_2_30, music::makeRoot, nullptr, true, music::openRoute, music::route,
         music::kRoutes},
        {"settings", "设置", "Settings", &icon::gear_alt_fill_30, settings::makeRoot, nullptr, true, settings::openRoute,
         settings::route, settings::routes()},
    };
    // Home has one page: the grid rows above the dock.
    namespace m = ui::metrics;
    int slots = (m::kDockY - m::kHomeFirstY) / m::kHomeRowPitch * m::kHomeColumns;
    for (const sys::AppInfo& app : table) slots -= app.dock ? 0 : 1;
    // Apps left out are named in one banner per reason, critical so Do Not Disturb
    // does not drop it: it is posted once.
    std::string taken, full;
    for (sys::AppInfo& app : gInstalled) {
        bool clash = std::any_of(table.begin(), table.end(),
                                 [&](const sys::AppInfo& other) { return std::strcmp(other.id, app.id) == 0; });
        if (clash || slots <= 0) {
            std::fprintf(stderr, "wasm: %s left out: %s\n", app.id, clash ? "id taken" : "Home is full");
            std::string& names = clash ? taken : full;
            names += (names.empty() ? "" : L("、", ", "));
            names += app.name();
            continue;
        }
        --slots;
        app.dock = false;
        table.push_back(std::move(app));
    }
    if (!taken.empty()) {
        svc::notify::post({.icon = "bell_fill",
                           .title = taken,
                           .message = L("与内置应用的 id 相同，未添加", "Not added: a built-in app has its id"),
                           .critical = true});
    }
    if (!full.empty()) {
        svc::notify::post({.icon = "bell_fill",
                           .title = full,
                           .message = L("主屏已满，未添加", "Not added: Home is full"),
                           .critical = true});
    }
    return table;
}

}  // namespace

}  // namespace app

namespace sys {

const std::vector<AppInfo>& apps() {
    static const std::vector<AppInfo> table = app::makeTable();
    return table;
}

void setInstalledApps(std::vector<AppInfo> installed) {
    app::gInstalled = std::move(installed);
}

const AppInfo* findApp(const char* id) {
    for (const AppInfo& app : apps()) {
        if (std::strcmp(app.id, id) == 0) return &app;
    }
    return nullptr;
}

const char* AppInfo::name() const {
    return L(nameZh, nameEn);
}

}  // namespace sys
