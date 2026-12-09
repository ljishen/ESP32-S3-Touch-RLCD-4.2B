// Weather: current conditions, the next 24 hours, 7 days and the day's details
// for the place found by IP or picked by search.
#pragma once

#include <memory>

#include "ui/screen.h"

namespace app::weather {

std::unique_ptr<ui::Screen> makeRoot();
// The city list and search, pushed from the main screen.
std::unique_ptr<ui::Screen> makeCities();

}  // namespace app::weather
