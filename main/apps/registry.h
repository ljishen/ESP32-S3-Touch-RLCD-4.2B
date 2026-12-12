// The app table (sys::apps() is defined in registry.cpp) and the placeholder
// screens that the shell tests use in place of the real apps.
//
// An app lives in main/apps/<name>/ and provides
//   namespace app::<name> { std::unique_ptr<ui::Screen> makeRoot(); }
// (and optionally `void openRoute(ui::NavStack&, const char* route)` with its routes). To add one,
// include its header in registry.cpp, give it a row there and an AppIndex here.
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
