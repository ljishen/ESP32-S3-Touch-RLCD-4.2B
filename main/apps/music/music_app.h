// Music: the songs on the card and internet radio under a tab bar, a mini player
// above it and Now Playing as a sheet. Playback, queue and volume live in
// svc/audio.h, so the music carries on when the app is left.
#pragma once

#include <memory>
#include <string>

#include "ui/nav_stack.h"

#include "ui/screen.h"

namespace app::music {

std::unique_ptr<ui::Screen> makeRoot();
// Routes, by tab: shows that tab.
inline constexpr const char* kRoutes[] = {"library", "radio"};
void openRoute(ui::NavStack& nav, const char* route);
// The route of the tab showing.
std::string route(const ui::NavStack& nav);

}  // namespace app::music
