// Clock: Alarm, Stopwatch and Timer under a tab bar. All three live in
// svc/alarms.h, so they keep going when the app is left.
#pragma once

#include <memory>
#include <string>

#include "ui/nav_stack.h"
#include "ui/screen.h"

namespace app::clock {

std::unique_ptr<ui::Screen> makeRoot();
// Routes, by tab: shows that tab.
inline constexpr const char* kRoutes[] = {"alarm", "stopwatch", "timer"};
void openRoute(ui::NavStack& nav, const char* route);
// The route of the tab showing.
std::string route(const ui::NavStack& nav);

}  // namespace app::clock
