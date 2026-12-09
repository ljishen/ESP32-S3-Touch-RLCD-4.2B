// Built-in 6x10 ASCII font for diagnostics and for tests that must not depend on
// the generated faces.
#pragma once

#include "gfx/font.h"

namespace gfx {

// Printable ASCII (0x20..0x7E), fixed 6 px advance, 10 px line height.
const Font& debugFont();

}  // namespace gfx
