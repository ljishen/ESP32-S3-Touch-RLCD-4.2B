// One paging rule for every surface that turns pages under the finger: ScrollView
// paging (StandBy's pages and faces, Home), Calendar's months and the Photos viewer.
// They used to decide with three thresholds of their own. ScrollView adds its own
// handling of pages caught two pages on: see ScrollView::endDrag.
#pragma once

namespace ui::paging {

// px/s along the axis: a release faster than this turns the page.
inline constexpr float kFlick = 300.0f;

// Pages to move (-1, 0 or 1) when a drag lets go. `shift`: how far the pages have
// moved toward the next one, in px, from the page they rested on or were heading
// for when the finger came down; `velocity`: the release speed in the same sense
// (px/s); `caught`: the finger came down on moving pages. A flick goes the way it
// was flicked (a second flick turns a second page), except back across a drag from
// rest, which only lets the page go back; otherwise past half a page turns it.
int step(float shift, float velocity, float pageLength, bool caught);

// For pages that draw only the page and the neighbour showing beside it (Calendar,
// Photos): a step away from the side that shows is dropped, so the page goes home
// instead of to a page that is not drawn.
int towardShown(int step, float shift);

// What the pages show for `over` px of finger travel past the first or last page,
// and the inverse, so pages caught out there do not jump under the finger.
float rubberBand(float over, float span);
float unRubberBand(float shown, float span);

}  // namespace ui::paging
