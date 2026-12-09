#include "apps/registry.h"
#include "apps/home/home.h"
#include "apps/music/music_app.h"
#include "apps/photos/photos.h"

#include <cstring>

#include "apps/calculator/calculator_app.h"
#include "apps/calendar/calendar.h"
#include "apps/clock/clock_app.h"
#include "apps/settings/settings_app.h"
#include "apps/weather/weather.h"
#include "core/l10n.h"
#include "gfx/icons.h"

namespace app {

namespace {

bool gPlaceholders = false;

template <int... Index>
void substitutePlaceholders(std::vector<sys::AppInfo>& table, std::integer_sequence<int, Index...>) {
    ((table[Index].makeRoot = placeholder<Index>, table[Index].openRoute = nullptr, table[Index].route = nullptr), ...);
}

std::vector<sys::AppInfo> makeTable() {
    namespace icon = gfx::icon;
    // Order matches AppIndex.
    std::vector<sys::AppInfo> table = {
        {"calendar", "日历", "Calendar", &icon::calendar_30, calendar::makeRoot, drawCalendarIcon, false},
        {"photos", "照片", "Photos", &icon::photo_fill_30, photos::makeRoot, nullptr, false},
        {"home", "家居", "Home", &icon::house_fill_30, home::makeRoot, nullptr, false},
        {"calculator", "计算器", "Calculator", &icon::plus_slash_minus_30, calculator::makeRoot, nullptr, false},
        {"clock", "时钟", "Clock", &icon::clock_fill_30, clock::makeRoot, drawClockIcon, true, clock::openRoute,
         clock::route},
        {"weather", "天气", "Weather", &icon::cloud_sun_fill_30, weather::makeRoot, nullptr, true},
        {"music", "音乐", "Music", &icon::music_note_2_30, music::makeRoot, nullptr, true, music::openRoute, music::route},
        {"settings", "设置", "Settings", &icon::gear_alt_fill_30, settings::makeRoot, nullptr, true, settings::openRoute,
         settings::route},
    };
    if (gPlaceholders) substitutePlaceholders(table, std::make_integer_sequence<int, kAppCount>{});
    return table;
}

}  // namespace

void usePlaceholders(bool on) {
    gPlaceholders = on;
}

}  // namespace app

namespace sys {

const std::vector<AppInfo>& apps() {
    static const std::vector<AppInfo> table = app::makeTable();
    return table;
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
