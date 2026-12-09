// Minimal PNG writer for 1-bit images: screenshots from the simulator and the
// device. Uncompressed (stored deflate blocks), so it needs no working memory
// beyond the output; a 400 x 300 frame is about 15 KB.
#pragma once

#include <cstdint>
#include <vector>

#include "gfx/canvas.h"

namespace gfx {

// Ink is written as black, paper as white.
std::vector<uint8_t> encodePng(const Bitmap& image);
bool writePng(const char* path, const Bitmap& image);

}  // namespace gfx
