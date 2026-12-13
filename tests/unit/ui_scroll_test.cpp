#include <cmath>
#include <string>

#include "test.h"
#include "ui/metrics.h"
#include "ui/motion.h"
#include "ui/scroll_view.h"
#include "ui_test_util.h"

namespace {

using uitest::run;
using uitest::settle;

struct Row : ui::View {
    std::string log;
    bool wantsTouch() const override { return true; }
    void touch(const ui::TouchEvent& e) override { log += "DMUC"[static_cast<int>(e.phase)]; }
};

// A 200 px tall vertical scroll view over 1000 px of content with one touchable row.
struct Fixture {
    ui::View root{core::Rect{0, 0, 400, 300}};
    ui::ScrollView scroll;
    Row row;
    ui::TouchDispatcher dispatcher{&root};
    uitest::Finger finger{dispatcher};

    explicit Fixture(ui::ScrollView::Axis axis = ui::ScrollView::Axis::Vertical) : scroll(axis) {
        scroll.frame = {0, 50, 400, 200};
        scroll.setContentLength(1000);
        row.frame = {0, 0, 400, 1000};
        scroll.content().add(&row);
        root.add(&scroll);
        root.layoutIfNeeded();
    }

    // Flicks upwards at about `speed` px/s and returns the distance coasted after release.
    int fling(int speed) {
        scroll.scrollTo(0);
        finger.down(200, 240);
        int steps = 10;
        finger.move(0, -speed * steps / 100, steps);
        finger.up();
        int released = scroll.offset();
        settle();
        return scroll.offset() - released;
    }
};

}  // namespace

TEST(ui_scroll_tracks_finger_one_to_one_after_slop) {
    Fixture f;
    f.finger.down(200, 200);
    CHECK_EQ(f.row.log, std::string("D"));
    f.finger.move(0, -8, 4);
    CHECK_EQ(f.scroll.offset(), 0);  // inside the slop nothing moves
    CHECK(!f.scroll.dragging());
    f.finger.move(0, -2, 1);  // crosses it: stolen, but no jump
    CHECK(f.scroll.dragging());
    CHECK_EQ(f.row.log.back(), 'C');
    CHECK_EQ(f.scroll.offset(), 0);
    f.finger.move(0, -60, 6);
    CHECK_EQ(f.scroll.offset(), 60);
    CHECK_EQ(f.scroll.content().frame.y, -60);
    f.finger.move(0, 25, 5);
    CHECK_EQ(f.scroll.offset(), 35);
    f.finger.rest(200);
    f.finger.up();
    CHECK(!f.scroll.decelerating());  // released at rest: stays put
    CHECK_EQ(f.scroll.offset(), 35);
}

TEST(ui_scroll_ignores_cross_axis_drags) {
    Fixture f;
    f.finger.down(200, 200);
    f.finger.move(-60, -5, 6);
    f.finger.up();
    CHECK_EQ(f.scroll.offset(), 0);
    CHECK_EQ(f.row.log.back(), 'U');  // the row kept the gesture
}

TEST(ui_scroll_momentum_grows_with_velocity) {
    Fixture f;
    int last = 0;
    for (int speed : {200, 400, 800, 1200}) {
        int coasted = f.fling(speed);
        CHECK(coasted > last);
        last = coasted;
    }
    // 0.998/ms decay carries v/2 pixels: about 200 px from 400 px/s.
    int coasted = f.fling(400);
    CHECK(coasted > 150 && coasted < 230);
    CHECK(f.scroll.offset() <= f.scroll.maxOffset());
}

TEST(ui_scroll_touch_stops_momentum_without_pressing_rows) {
    Fixture f;
    f.fling(0);
    f.finger.down(200, 240);
    f.finger.move(0, -100, 10);
    f.finger.up();
    run(60);
    CHECK(f.scroll.decelerating());
    f.row.log.clear();
    f.finger.down(200, 150);
    CHECK(!f.scroll.decelerating());
    int held = f.scroll.offset();
    run(200);
    CHECK_EQ(f.scroll.offset(), held);
    f.finger.up();
    CHECK_EQ(f.row.log, std::string(""));  // the stopping touch is not a tap
    CHECK_EQ(f.scroll.offset(), held);
}

TEST(ui_scroll_rubber_band_returns_exactly_to_bounds) {
    Fixture f;
    f.finger.down(200, 100);
    f.finger.move(0, 150, 15);  // pull down at the top
    int pulled = -f.scroll.offset();
    CHECK(pulled > 30 && pulled < 100);  // resists: well under the 140 px of travel
    f.finger.rest(150);
    f.finger.up();
    CHECK(f.scroll.decelerating());
    uint32_t took = 0;
    for (; f.scroll.decelerating() && took < 2000; took += 20) run(20);
    CHECK(took <= 600);
    CHECK_EQ(f.scroll.offset(), 0);
    settle();  // the indicator's fade

    f.scroll.scrollTo(f.scroll.maxOffset());
    CHECK_EQ(f.scroll.maxOffset(), 800);
    f.finger.down(200, 200);
    f.finger.move(0, -120, 12);
    CHECK(f.scroll.offset() > 800);
    f.finger.rest(150);
    f.finger.up();
    settle();
    CHECK_EQ(f.scroll.offset(), 800);
}

TEST(ui_scroll_momentum_into_the_end_bounces_back) {
    Fixture f;
    f.scroll.scrollTo(700);
    f.finger.down(200, 240);
    f.finger.move(0, -150, 10);  // 1500 px/s towards the end, 100 px away
    f.finger.up();
    int peak = 0;
    while (ui::animator::active()) {
        run(20);
        peak = std::max(peak, f.scroll.offset());
    }
    CHECK(peak > 800 && peak < 860);  // overshoots a little
    CHECK_EQ(f.scroll.offset(), 800);

    f.scroll.bounces = false;
    f.scroll.scrollTo(700);
    f.finger.down(200, 240);
    f.finger.move(0, -150, 10);
    f.finger.up();
    peak = 0;
    while (ui::animator::active()) {
        run(20);
        peak = std::max(peak, f.scroll.offset());
    }
    CHECK_EQ(peak, 800);
    CHECK_EQ(f.scroll.offset(), 800);
}

TEST(ui_scroll_paging_snaps_to_pages) {
    Fixture f(ui::ScrollView::Axis::Horizontal);
    f.scroll.paging = true;
    f.scroll.setContentLength(1200);  // three pages of 400
    f.root.layoutIfNeeded();
    int changed = -1;
    f.scroll.onPageChanged = [&](int page) { changed = page; };
    CHECK_EQ(f.scroll.pageCount(), 3);

    f.finger.down(300, 150);
    f.finger.move(-120, 0, 12);  // a slow drag less than half way...
    f.finger.rest(200);
    f.finger.up();
    settle();
    CHECK_EQ(f.scroll.offset(), 0);  // ...falls back
    CHECK_EQ(changed, -1);

    f.finger.down(300, 150);
    f.finger.move(-230, 0, 23);  // past half way
    f.finger.rest(200);
    f.finger.up();
    settle();
    CHECK_EQ(f.scroll.offset(), 400);
    CHECK_EQ(changed, 1);

    f.finger.down(300, 150);
    f.finger.move(-60, 0, 6);  // a short flick turns exactly one page
    f.finger.up();
    settle();
    CHECK_EQ(f.scroll.offset(), 800);
    CHECK_EQ(f.scroll.page(), 2);

    f.finger.down(300, 150);
    f.finger.move(-200, 0, 5);  // a hard flick at the last page comes back
    f.finger.up();
    settle();
    CHECK_EQ(f.scroll.offset(), 800);

    f.scroll.setPage(0);
    settle();
    CHECK_EQ(f.scroll.offset(), 0);

    // Two quick flicks turn two pages: the second catches the first in flight.
    changed = -1;
    f.finger.down(300, 150);
    f.finger.move(-60, 0, 6);
    f.finger.up();
    run(60);
    CHECK(f.scroll.offset() > 0 && f.scroll.offset() < 400);
    f.finger.down(300, 150);
    f.finger.move(-60, 0, 6);
    f.finger.up();
    settle();
    CHECK_EQ(f.scroll.offset(), 800);
    CHECK_EQ(changed, 2);
}

TEST(ui_scroll_pull_to_refresh) {
    Fixture f;
    int refreshes = 0;
    f.scroll.onRefresh = [&] { ++refreshes; };
    f.finger.down(200, 80);
    f.finger.move(0, 60, 6);  // not far enough
    f.finger.rest(150);
    f.finger.up();
    settle();
    CHECK_EQ(refreshes, 0);
    CHECK_EQ(f.scroll.offset(), 0);

    f.finger.down(200, 60);
    f.finger.move(0, 230, 23);
    CHECK(f.scroll.offset() <= -ui::metrics::kRefreshThreshold);
    f.finger.rest(150);
    f.finger.up();
    CHECK_EQ(refreshes, 1);
    CHECK(f.scroll.refreshing());
    run(1000);
    CHECK_EQ(f.scroll.offset(), -ui::metrics::kRefreshThreshold);  // held open for the spinner
    f.scroll.endRefreshing();
    settle();
    CHECK(!f.scroll.refreshing());
    CHECK_EQ(f.scroll.offset(), 0);
}

TEST(ui_scroll_insets_reveal_and_short_content) {
    Fixture f;
    f.scroll.setContentInsets(40, 20);
    f.root.layoutIfNeeded();
    CHECK_EQ(f.scroll.content().frame.y, 40);
    CHECK_EQ(f.scroll.maxOffset(), 860);
    f.scroll.reveal(500, 40, false);
    CHECK_EQ(f.scroll.offset(), 400);  // just enough to bring the range in above the trailing inset
    f.scroll.reveal(500, 40, false);
    CHECK_EQ(f.scroll.offset(), 400);
    int seen = -1;
    f.scroll.onScroll = [&](int offset) { seen = offset; };
    f.scroll.scrollTo(5000);
    CHECK_EQ(seen, 860);

    // Content that fits does not scroll, and a shrinking content clamps the offset.
    f.scroll.setContentLength(100);
    f.root.layoutIfNeeded();
    CHECK_EQ(f.scroll.offset(), 0);
    f.finger.down(200, 100);
    f.finger.move(0, 40, 4);
    CHECK(!f.scroll.dragging());
    f.finger.up();
}

TEST(ui_scroll_paging_caught_goes_to_the_nearest_page) {
    Fixture f(ui::ScrollView::Axis::Horizontal);
    f.scroll.paging = true;
    f.scroll.setContentLength(1600);  // four pages of 400
    f.root.layoutIfNeeded();
    auto twoFlicks = [&](uint32_t catchAfter = 40) {
        f.scroll.setPage(0, false);
        f.finger.down(300, 150);
        f.finger.move(-60, 0, 6);
        f.finger.up();
        run(60);
        f.finger.down(300, 150);
        f.finger.move(-60, 0, 6);
        f.finger.up();
        run(catchAfter);
    };
    // Caught on the way to page 2, dragged back near page 0 and let go slowly: page 0,
    // the nearest, not one page short of page 2.
    twoFlicks();
    CHECK(f.scroll.offset() > 200 && f.scroll.offset() < 400);
    f.finger.down(40, 150);
    f.finger.move(f.scroll.offset() - 60, 0, 30);
    f.finger.rest(200);
    f.finger.up();
    settle();
    CHECK_EQ(f.scroll.offset(), 0);
    // The same, flicked back at the end: still page 0, behind the finger.
    twoFlicks();
    f.finger.down(40, 150);
    f.finger.move(f.scroll.offset() - 160, 0, 20);
    f.finger.move(60, 0, 3);
    f.finger.up();
    settle();
    CHECK_EQ(f.scroll.offset(), 0);
    // Caught past page 1 on the way to page 2, dragged back less than a page and
    // flicked on: page 2, the next past the finger, not page 3.
    twoFlicks(120);
    CHECK(f.scroll.offset() > 500 && f.scroll.offset() < 800);
    f.finger.down(40, 150);
    f.finger.move(f.scroll.offset() - 460, 0, 20);
    f.finger.rest(100);
    f.finger.move(-60, 0, 3);
    f.finger.up();
    settle();
    CHECK_EQ(f.scroll.offset(), 800);
    // Dragged back near page 0 and flicked on: page 1, the next past the finger, not page 3.
    twoFlicks();
    f.finger.down(40, 150);
    f.finger.move(f.scroll.offset() - 20, 0, 30);
    f.finger.move(-60, 0, 3);
    f.finger.up();
    settle();
    CHECK_EQ(f.scroll.offset(), 400);
}
