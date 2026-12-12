// Settings: the grouped list of everything the user can change, each row working
// directly against the service that owns the value.
#pragma once

#include <memory>
#include <span>
#include <string>

#include "ui/nav_stack.h"
#include "ui/screen.h"

namespace app::settings {

std::unique_ptr<ui::Screen> makeRoot();
// Every page the root and General link to, by route: "wifi" (Control Center's
// long press, the status bar), "weather", "language" (General > Language & Region), ...
std::span<const char* const> routes();
// Shows the page of a route, over the pages that lead to it.
void openRoute(ui::NavStack& nav, const char* route);
// "language" while that page is on top (the one place the language is changed
// from, which must not throw the user back to the root); "" elsewhere.
std::string route(const ui::NavStack& nav);

}  // namespace app::settings
