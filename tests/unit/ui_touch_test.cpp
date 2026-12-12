#include <cmath>
#include <memory>
#include <string>

#include "test.h"
#include "ui/motion.h"
#include "ui/touch_dispatch.h"
#include "ui_test_util.h"

namespace {

using Phase = ui::TouchEvent::Phase;

// Records what it is sent, one letter per phase.
struct Probe : ui::View {
    std::string log;
    ui::TouchEvent last;
    bool locks = false;
    bool wantsTouch() const override { return true; }
    bool locksTouch() const override { return locks; }
    void touch(const ui::TouchEvent& e) override {
        log += "DMUC"[static_cast<int>(e.phase)];
        last = e;
    }
};

// Steals once the finger has moved 8 px vertically, like a scroll view.
struct Thief : Probe {
    int asked = 0;
    bool stealOnDown = false;
    bool shouldSteal(const ui::TouchEvent& e) override {
        ++asked;
        if (e.phase == Phase::Down) return stealOnDown;
        return std::abs(e.delta().y) > ui::motion::kTouchSlop;
    }
};

struct Tree {
    ui::View root{core::Rect{0, 0, 400, 300}};
    Thief outer;
    Probe inner;
    ui::TouchDispatcher dispatcher{&root};
    uitest::Finger finger{dispatcher};

    Tree() {
        outer.frame = {20, 40, 300, 200};
        inner.frame = {10, 10, 100, 50};
        root.add(&outer);
        outer.add(&inner);
    }
};

}  // namespace

TEST(ui_touch_hits_deepest_view_in_its_coordinates) {
    Tree t;
    t.finger.down(50, 70);  // inner spans screen (30,50)..(130,100)
    CHECK(t.dispatcher.target() == &t.inner);
    CHECK_EQ(t.inner.log, std::string("D"));
    CHECK(t.inner.last.pos == (core::Point{20, 20}));
    t.finger.move(4, 0, 2);
    t.finger.up();
    CHECK_EQ(t.inner.log, std::string("DMMU"));
    CHECK(t.inner.last.start == (core::Point{20, 20}));
    CHECK(t.inner.last.pos == (core::Point{24, 20}));
    CHECK_EQ(t.outer.log, std::string(""));
    CHECK(!t.dispatcher.touching());

    t.finger.down(200, 200);  // outside inner, inside outer
    CHECK(t.dispatcher.target() == &t.outer);
    t.finger.up();
    t.finger.down(390, 290);  // nothing there
    CHECK(t.dispatcher.target() == nullptr);
    t.finger.up();
}

TEST(ui_touch_hidden_and_disabled_views_are_skipped) {
    Tree t;
    t.inner.hidden = true;
    t.finger.down(50, 70);
    CHECK(t.dispatcher.target() == &t.outer);
    t.finger.up();
    t.inner.hidden = false;
    t.outer.enabled = false;  // disables the subtree
    t.finger.down(50, 70);
    CHECK(t.dispatcher.target() == nullptr);
    t.finger.up();
}

TEST(ui_touch_ancestor_steals_after_slop_and_target_is_cancelled) {
    Tree t;
    t.finger.down(50, 70);
    t.finger.move(0, 6, 3);  // within the slop
    CHECK_EQ(t.inner.log, std::string("DMMM"));
    CHECK_EQ(t.outer.log, std::string(""));
    t.finger.move(0, 6, 1);  // 12 px: past it
    CHECK_EQ(t.inner.log, std::string("DMMMMC"));
    // The thief gets the move that crossed the slop, in its own coordinates, and no Down.
    CHECK_EQ(t.outer.log, std::string("M"));
    CHECK(t.outer.last.pos == (core::Point{30, 42}));
    CHECK(t.outer.last.start == (core::Point{30, 30}));
    CHECK(t.dispatcher.target() == &t.outer);
    t.finger.move(0, 10, 2);
    t.finger.up();
    CHECK_EQ(t.outer.log, std::string("MMMU"));
    CHECK_EQ(t.inner.log, std::string("DMMMMC"));
}

TEST(ui_touch_locked_target_is_not_stolen_from) {
    Tree t;
    t.inner.locks = true;
    t.finger.down(50, 70);
    int askedAfterDown = t.outer.asked;
    t.finger.move(0, 30, 3);
    t.finger.up();
    CHECK_EQ(t.inner.log, std::string("DMMMU"));
    CHECK_EQ(t.outer.asked, askedAfterDown);
}

TEST(ui_touch_steal_on_down_gives_the_thief_the_down) {
    Tree t;
    t.outer.stealOnDown = true;
    t.finger.down(50, 70);
    CHECK_EQ(t.inner.log, std::string(""));
    CHECK_EQ(t.outer.log, std::string("D"));
    t.finger.up();
    CHECK_EQ(t.outer.log, std::string("DU"));
}

TEST(ui_touch_velocity_tracks_a_steady_drag) {
    Tree t;
    t.finger.down(200, 100);
    t.finger.move(100, -40, 20);  // 200 ms: 500 px/s right, 200 px/s up
    CHECK(std::fabs(t.dispatcher.velocityX() - 500) < 25);
    CHECK(std::fabs(t.dispatcher.velocityY() + 200) < 15);
    t.finger.up();  // lifting one sample later keeps the speed
    CHECK(std::fabs(t.outer.last.vx - 500) < 25);
    CHECK(t.outer.last.phase == Phase::Up);

    t.finger.down(200, 100);
    t.finger.move(100, 0, 20);
    t.finger.rest(150);  // the finger stops before lifting: no flick
    t.finger.up();
    CHECK(std::fabs(t.outer.last.vx) < 10);
}

// Two samples in one millisecond: the second one's travel is not lost, it counts
// with the next sample (the shell's edge gestures once dropped it).
TEST(ui_touch_velocity_keeps_travel_of_a_repeated_timestamp) {
    ui::VelocityTracker v;
    v.start({0, 0}, 0);
    for (uint32_t t = 10; t <= 200; t += 10) v.add({static_cast<int>(t), 0}, t);  // 1000 px/s
    v.add({205, 0}, 200);  // same millisecond, 5 px further
    CHECK_EQ(v.last().x, 200);
    v.add({215, 0}, 210);  // 15 px in 10 ms: 1500 px/s
    CHECK(v.vx() > 1100);
}

TEST(ui_touch_prefilter_consumes_and_cancels) {
    Tree t;
    bool claim = false;
    t.dispatcher.preFilter = [&](const hal::touch::Sample&) { return claim; };
    t.finger.down(50, 70);
    t.finger.move(2, 0, 1);
    claim = true;  // the shell recognises an edge gesture mid-contact
    t.finger.move(2, 0, 1);
    CHECK_EQ(t.inner.log, std::string("DMC"));
    claim = false;  // even if it lets go, the views see no more of this contact
    t.finger.move(2, 0, 2);
    t.finger.up();
    CHECK_EQ(t.inner.log, std::string("DMC"));
    t.finger.down(50, 70);
    t.finger.up();
    CHECK_EQ(t.inner.log, std::string("DMCDU"));

    claim = true;  // consumed from the start: nothing reaches the views
    t.finger.down(50, 70);
    t.finger.up();
    CHECK_EQ(t.inner.log, std::string("DMCDU"));
}

TEST(ui_touch_cancel_and_target_destroyed_mid_gesture) {
    Tree t;
    t.finger.down(50, 70);
    t.dispatcher.cancel();
    t.finger.move(0, 3, 1);
    t.finger.up();
    CHECK_EQ(t.inner.log, std::string("DC"));

    auto doomed = std::make_unique<Probe>();
    doomed->frame = {200, 100, 50, 50};
    t.outer.add(doomed.get());
    t.finger.down(240, 160);
    CHECK(t.dispatcher.target() == doomed.get());
    doomed.reset();
    CHECK(t.dispatcher.target() == nullptr);
    t.finger.move(0, 3, 1);  // must not touch freed memory
    t.finger.up();
}

TEST(ui_view_tree_ownership_and_coordinates) {
    ui::View root{core::Rect{5, 5, 100, 100}};
    auto* owned = root.addOwned(std::make_unique<Probe>());
    owned->frame = {10, 20, 30, 30};
    CHECK(owned->parent() == &root);
    CHECK(owned->toScreen({1, 1}) == (core::Point{16, 26}));
    CHECK(owned->fromScreen({16, 26}) == (core::Point{1, 1}));
    CHECK(owned->isDescendantOf(&root));
    ui::ViewRef ref(owned);
    std::unique_ptr<ui::View> back = root.release(owned);
    CHECK(back.get() == owned);
    CHECK(owned->parent() == nullptr);
    CHECK(root.children().empty());
    back.reset();
    CHECK(ref.get() == nullptr);

    // A parent that dies first leaves its unowned children orphaned, not dangling.
    Probe child;
    {
        ui::View parent;
        parent.add(&child);
        CHECK(child.parent() == &parent);
    }
    CHECK(child.parent() == nullptr);
}
