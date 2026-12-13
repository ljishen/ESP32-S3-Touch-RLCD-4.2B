#include <cmath>

#include "test.h"
#include "ui/paging.h"

using ui::paging::kFlick;
using ui::paging::rubberBand;
using ui::paging::step;
using ui::paging::towardShown;
using ui::paging::unRubberBand;

// Shift and velocity toward the next page are positive.
TEST(ui_paging_turns_past_half_way) {
    CHECK_EQ(step(100, 0, 400, false), 0);
    CHECK_EQ(step(201, 0, 400, false), 1);
    CHECK_EQ(step(-100, 0, 400, false), 0);
    CHECK_EQ(step(-201, 0, 400, false), -1);
    CHECK_EQ(step(0, 0, 400, false), 0);
}

TEST(ui_paging_turns_on_a_flick) {
    CHECK_EQ(step(20, kFlick + 1, 400, false), 1);
    CHECK_EQ(step(-20, -kFlick - 1, 400, false), -1);
    CHECK_EQ(step(20, kFlick - 1, 400, false), 0);
    // A flick back against a drag from rest returns to the page showing.
    CHECK_EQ(step(300, -kFlick - 1, 400, false), 0);
    CHECK_EQ(step(-300, kFlick + 1, 400, false), 0);
    // A slow drift back does not undo a drag past half way.
    CHECK_EQ(step(300, -kFlick + 1, 400, false), 1);
}

TEST(ui_paging_a_second_flick_turns_a_second_page) {
    // Caught on its way to the next page (still short of it), a flick on turns again,
    // and a flick back goes back.
    CHECK_EQ(step(-150, kFlick + 1, 400, true), 1);
    CHECK_EQ(step(-150, -kFlick - 1, 400, true), -1);
    // Caught and let go slowly, it goes to the nearer page.
    CHECK_EQ(step(-150, 0, 400, true), 0);
}

TEST(ui_paging_toward_the_page_showing) {
    // Pages that draw only the neighbour showing do not turn away from it.
    CHECK_EQ(towardShown(1, -150), 0);
    CHECK_EQ(towardShown(-1, 150), 0);
    CHECK_EQ(towardShown(-1, -150), -1);
    CHECK_EQ(towardShown(1, 150), 1);
    CHECK_EQ(towardShown(1, 0), 1);
    CHECK_EQ(towardShown(0, 150), 0);
}

TEST(ui_paging_rubber_band_resists_more_the_further_it_goes) {
    CHECK(rubberBand(0, 412) == 0);
    float near = rubberBand(50, 412), far = rubberBand(200, 412), farther = rubberBand(400, 412);
    CHECK(near > 0 && near < 50);
    CHECK(far > near && far < 200);
    CHECK(farther - far < far - near);
    CHECK(rubberBand(100000, 412) < 412);
    CHECK(std::fabs(rubberBand(-200, 412) + far) < 0.001f);
    // Unbanding gives back the finger travel.
    CHECK(std::fabs(unRubberBand(far, 412) - 200) < 0.01f);
    CHECK(std::fabs(unRubberBand(-far, 412) + 200) < 0.01f);
}
