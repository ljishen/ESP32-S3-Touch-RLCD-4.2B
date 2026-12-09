// Geometry of the Photos app, kept apart from the screens so it can be tested: the
// thumbnail grid, and where a swipe between pictures comes to rest.
#pragma once

#include "core/geom.h"

namespace app::photos {

// Thumbnails are drawn 1:1 (a dithered picture cannot be scaled), so three 100 px
// columns leave 100 px to share out: the same 25 px around and between them.
inline constexpr int kColumns = 3;
inline constexpr int kThumbW = 100;
inline constexpr int kThumbH = 75;
inline constexpr int kGutter = 25;
inline constexpr int kRowPitch = kThumbH + kGutter;
inline constexpr int kGridTop = 8;      // below the large title
inline constexpr int kFooterHeight = 49;  // the count line: 16 above, 17 of text, 16 below

inline constexpr int kPageGap = 12;     // paper between two pictures while swiping
inline constexpr int kPagePitch = 400 + kPageGap;
inline constexpr float kPageFlick = 300.0f;  // px/s: a faster release turns the page

// Thumbnail `index`, in the grid's own coordinates.
core::Rect cellRect(int index);
// The thumbnail under `p`, or -1 in a gutter or past the last one.
int cellAt(core::Point p, int count);
// Height of the grid with its footer.
int gridHeight(int count);

// Which way a released swipe goes: +1 next picture, -1 previous, 0 back to the one
// showing. `offset` is how far the picture has followed the finger (negative =
// towards the next one), `velocity` the release speed in px/s. A flick against the
// drag, and a swipe past either end of the library, return to the picture.
int pageStep(float offset, float velocity, int index, int count);
// How far a picture follows a drag of `raw` pixels past the end of the library.
float pageRubberBand(float raw);

// The rectangle a fraction t of the way from `from` to `to`.
core::Rect lerpRect(core::Rect from, core::Rect to, float t);

}  // namespace app::photos
