// The app table (sys::apps() is defined in registry.cpp) and the stand-ins used
// until an app exists.
//
// To add the real app `clock`: create main/apps/clock/ with a function
//   namespace app::clock { std::unique_ptr<ui::Screen> makeRoot(); }
// (and optionally `void openRoute(ui::NavStack&, const char* route)`), include its
// header in registry.cpp and replace `placeholder<kClock>` in that app's row.
#pragma once

#include <memory>

#include "sys/app.h"

namespace app {

// Row of each app in sys::apps().
enum AppIndex : int {
    kCalendar, kPhotos, kHome, kCalculator,  // grid
    kClock, kWeather, kMusic, kSettings,     // dock
    kAppCount
};

// A titled "coming soon" screen with one row that pushes a second level.
std::unique_ptr<ui::Screen> makePlaceholder(int appIndex);
template <int Index>
std::unique_ptr<ui::Screen> placeholder() {
    return makePlaceholder(Index);
}

// Tests of the shell must not depend on the real apps: when set (before the first
// sys::apps() call; the simulator's --placeholders flag) every app is a placeholder.
void usePlaceholders(bool on);

// Live icons.
void drawCalendarIcon(gfx::Canvas& c, core::Rect rect);
void drawClockIcon(gfx::Canvas& c, core::Rect rect);

}  // namespace app
