// Calculator: a display over a keypad of circular keys. The arithmetic is in
// engine.h.
#pragma once

#include <memory>

#include "ui/screen.h"

namespace app::calculator {

std::unique_ptr<ui::Screen> makeRoot();

}  // namespace app::calculator
