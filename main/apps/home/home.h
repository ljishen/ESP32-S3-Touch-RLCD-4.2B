// Home: the indoor climate. The current temperature and humidity, large enough to
// read from across a room, then their history over a day or a week.
#pragma once

#include <memory>

#include "ui/screen.h"

namespace app::home {

std::unique_ptr<ui::Screen> makeRoot();

}  // namespace app::home
