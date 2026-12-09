// Settings: the grouped list of everything the user can change, each row working
// directly against the service that owns the value.
#pragma once

#include <memory>
#include <string>

#include "ui/nav_stack.h"
#include "ui/screen.h"

namespace app::settings {

std::unique_ptr<ui::Screen> makeRoot();
// "wifi" shows the Wi-Fi screen (Control Center's long press, the status bar).
// "language" shows General > Language & Region.
void openRoute(ui::NavStack& nav, const char* route);
// "language" while that page is on top (the one place the language is changed
// from, which must not throw the user back to the root); "" elsewhere.
std::string route(const ui::NavStack& nav);

}  // namespace app::settings
