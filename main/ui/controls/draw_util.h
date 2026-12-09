// Drawing helpers shared by the controls: optically centred text and the small
// glyphs (chevron, checkmark, plus, minus) that are crisper drawn from
// primitives than scaled from an icon.
#pragma once

#include <string>
#include <string_view>

#include "gfx/canvas.h"

namespace ui::draw {

// Top of the line box that centres `text` optically in [top, top + height): Latin
// and digits on their cap height, CJK on its em box. Centring the line box
// instead leaves text visibly low in a capsule, since the descender space is empty.
int opticalTop(const gfx::Font& font, std::string_view text, int top, int height);

// `text` cut to fit maxWidth, ending in an ellipsis when cut.
std::string ellipsize(std::string_view text, const gfx::Font& font, int maxWidth);

// One line in `box`: optically centred vertically, aligned horizontally, cut with
// an ellipsis when too wide. Returns the width drawn.
int text(gfx::Canvas& c, core::Rect box, std::string_view text, const gfx::Font& font,
         gfx::Align align = gfx::Align::Left, gfx::Paint paint = gfx::kInk);

// Byte length of the last UTF-8 character of `text` (0 when empty).
size_t lastCharLength(std::string_view text);
size_t charCount(std::string_view text);

void bitmapCentered(gfx::Canvas& c, const gfx::Bitmap& bitmap, core::Rect box,
                    gfx::Paint paint = gfx::kInk);

enum class Direction : uint8_t { Left, Right, Up, Down };
// A chevron whose long side is `size` pixels, centred on (cx, cy).
void chevron(gfx::Canvas& c, int cx, int cy, int size, Direction direction,
             gfx::Paint paint = gfx::kInk);
// The glyphs below are centred in `box` and sized to it.
void checkmark(gfx::Canvas& c, core::Rect box, gfx::Paint paint = gfx::kInk);
void plus(gfx::Canvas& c, core::Rect box, gfx::Paint paint = gfx::kInk);
void minus(gfx::Canvas& c, core::Rect box, gfx::Paint paint = gfx::kInk);

}  // namespace ui::draw
