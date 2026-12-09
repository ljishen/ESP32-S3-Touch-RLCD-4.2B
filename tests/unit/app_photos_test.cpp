// Photos app: the grid's geometry and where a swipe between pictures ends.
#include <cmath>

#include "apps/photos/layout.h"
#include "test.h"

using namespace app::photos;

TEST(photos_grid_cells_are_evenly_spaced) {
    CHECK_EQ(cellRect(0).x, 25);
    CHECK_EQ(cellRect(1).x, 150);
    CHECK_EQ(cellRect(2).x, 275);
    CHECK_EQ(cellRect(2).right(), 400 - 25);
    CHECK_EQ(cellRect(3).x, 25);
    CHECK_EQ(cellRect(3).y - cellRect(0).bottom(), kGutter);
    CHECK_EQ(cellRect(7).w, 100);
    CHECK_EQ(cellRect(7).h, 75);
}

TEST(photos_grid_hit_test) {
    for (int i = 0; i < 8; ++i) {
        core::Rect r = cellRect(i);
        CHECK_EQ(cellAt({r.x, r.y}, 8), i);
        CHECK_EQ(cellAt({r.right() - 1, r.bottom() - 1}, 8), i);
        CHECK_EQ(cellAt({r.midX(), r.midY()}, 8), i);
    }
    core::Rect first = cellRect(0);
    CHECK_EQ(cellAt({first.x - 1, first.midY()}, 8), -1);        // left margin
    CHECK_EQ(cellAt({first.right(), first.midY()}, 8), -1);      // gutter between columns
    CHECK_EQ(cellAt({first.midX(), first.bottom()}, 8), -1);     // gutter between rows
    CHECK_EQ(cellAt({first.midX(), first.y - 1}, 8), -1);        // above the first row
    CHECK_EQ(cellAt({399, first.midY()}, 8), -1);                // right margin
    CHECK_EQ(cellAt({-5, -5}, 8), -1);
    // The last row is not full: its empty places are not pictures.
    core::Rect absent = cellRect(8);
    CHECK_EQ(cellAt({absent.midX(), absent.midY()}, 8), -1);
    CHECK_EQ(cellAt({absent.midX(), absent.midY()}, 9), 8);
    CHECK_EQ(cellAt({first.midX(), first.midY()}, 0), -1);
}

TEST(photos_grid_height_counts_whole_rows) {
    int oneRow = kGridTop + kThumbH + kFooterHeight;
    CHECK_EQ(gridHeight(1), oneRow);
    CHECK_EQ(gridHeight(3), oneRow);
    CHECK_EQ(gridHeight(4), oneRow + kRowPitch);
    CHECK_EQ(gridHeight(9), oneRow + 2 * kRowPitch);
    // The footer starts under the last row.
    CHECK_EQ(gridHeight(8) - kFooterHeight, cellRect(7).bottom());
}

TEST(photos_page_turns_past_half_way) {
    CHECK_EQ(pageStep(-100, 0, 3, 10), 0);
    CHECK_EQ(pageStep(-kPagePitch / 2.0f - 1, 0, 3, 10), 1);
    CHECK_EQ(pageStep(100, 0, 3, 10), 0);
    CHECK_EQ(pageStep(kPagePitch / 2.0f + 1, 0, 3, 10), -1);
    CHECK_EQ(pageStep(0, 0, 3, 10), 0);
}

TEST(photos_page_turns_on_a_flick) {
    CHECK_EQ(pageStep(-20, -kPageFlick - 1, 3, 10), 1);
    CHECK_EQ(pageStep(20, kPageFlick + 1, 3, 10), -1);
    CHECK_EQ(pageStep(-20, -kPageFlick + 1, 3, 10), 0);
    // A flick back against a long drag returns to the picture showing.
    CHECK_EQ(pageStep(-300, kPageFlick + 1, 3, 10), 0);
    CHECK_EQ(pageStep(300, -kPageFlick - 1, 3, 10), 0);
    // A slow drift back does not undo a drag past half way.
    CHECK_EQ(pageStep(-300, kPageFlick - 1, 3, 10), 1);
}

TEST(photos_page_stops_at_the_ends) {
    CHECK_EQ(pageStep(300, 900, 0, 10), 0);
    CHECK_EQ(pageStep(-300, -900, 9, 10), 0);
    CHECK_EQ(pageStep(-300, -900, 8, 10), 1);
    CHECK_EQ(pageStep(300, 900, 1, 10), -1);
    CHECK_EQ(pageStep(-300, -900, 0, 1), 0);
}

TEST(photos_rubber_band_resists_more_the_further_it_goes) {
    CHECK(pageRubberBand(0) == 0);
    float near = pageRubberBand(50), far = pageRubberBand(200), farther = pageRubberBand(400);
    CHECK(near > 0 && near < 50);
    CHECK(far > near && far < 200);
    CHECK(farther - far < far - near);
    CHECK(pageRubberBand(100000) < kPagePitch);
    CHECK(std::fabs(pageRubberBand(-200) + far) < 0.001f);
}

TEST(photos_zoom_rect_runs_from_thumbnail_to_screen) {
    core::Rect thumb{150, 204, 100, 75}, screen{0, 0, 400, 300};
    CHECK(lerpRect(thumb, screen, 0) == thumb);
    CHECK(lerpRect(thumb, screen, 1) == screen);
    core::Rect half = lerpRect(thumb, screen, 0.5f);
    CHECK_EQ(half.x, 75);
    CHECK_EQ(half.y, 102);
    CHECK_EQ(half.w, 250);
    CHECK_EQ(half.right(), 325);
    // Always between the two, and never smaller than the thumbnail.
    for (int i = 0; i <= 20; ++i) {
        core::Rect r = lerpRect(thumb, screen, i / 20.0f);
        CHECK(r.x >= 0 && r.right() <= 400 && r.y >= 0 && r.bottom() <= 300);
        CHECK(r.w >= thumb.w && r.h >= thumb.h);
    }
}
