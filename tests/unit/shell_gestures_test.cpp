#include <string>
#include <vector>

#include "sys/shell/gestures.h"
#include "test.h"

namespace {

using sys::shell::Edge;
using sys::shell::EdgePan;
using sys::shell::EdgeRecognizer;
using sys::shell::panCompletes;

// A recognizer with everything it reported: one letter per phase, the last pan.
struct Rig {
    EdgeRecognizer recognizer;
    std::string log;
    EdgePan last{};
    std::vector<Edge> asked;
    bool allow = true;
    uint32_t now = 1000;

    Rig() {
        recognizer.canBegin = [this](Edge edge) {
            asked.push_back(edge);
            return allow;
        };
        recognizer.onPan = [this](const EdgePan& pan) {
            log += "BME"[static_cast<int>(pan.phase)];
            last = pan;
        };
    }
    // One sample `afterMs` later; returns whether the recognizer consumed it.
    bool feed(bool down, int x, int y, uint32_t afterMs = 10) {
        now += afterMs;
        return recognizer.feed({down, static_cast<int16_t>(x), static_cast<int16_t>(y), now});
    }
};

}  // namespace

TEST(shell_edge_zones) {
    CHECK(EdgeRecognizer::edgeAt({200, 299}) == Edge::Bottom);
    CHECK(EdgeRecognizer::edgeAt({200, 268}) == Edge::Bottom);
    CHECK(EdgeRecognizer::edgeAt({200, 267}) == Edge::None);
    CHECK(EdgeRecognizer::edgeAt({0, 150}) == Edge::Left);
    CHECK(EdgeRecognizer::edgeAt({15, 150}) == Edge::Left);
    CHECK(EdgeRecognizer::edgeAt({16, 150}) == Edge::None);
    // Only the right part of the status bar pulls Control Center down.
    CHECK(EdgeRecognizer::edgeAt({399, 0}) == Edge::TopRight);
    CHECK(EdgeRecognizer::edgeAt({260, 19}) == Edge::TopRight);
    CHECK(EdgeRecognizer::edgeAt({259, 19}) == Edge::None);
    CHECK(EdgeRecognizer::edgeAt({300, 20}) == Edge::None);
    // The corners: the home indicator's strip wins over the left, the left
    // has the rest of the bottom strip beside it and the top-left.
    CHECK(EdgeRecognizer::edgeAt({4, 296}) == Edge::Bottom);
    CHECK(EdgeRecognizer::edgeAt({4, 275}) == Edge::Left);
    CHECK(EdgeRecognizer::edgeAt({4, 4}) == Edge::Left);
}

TEST(shell_edge_claims_after_slop) {
    Rig rig;
    CHECK(!rig.feed(true, 200, 296));
    CHECK(rig.recognizer.candidate() == Edge::Bottom);
    CHECK(!rig.feed(true, 200, 290));  // within the slop: the views still have it
    CHECK(rig.asked.empty());
    CHECK(rig.feed(true, 200, 280));
    CHECK_EQ(rig.log, std::string("B"));
    CHECK(rig.last.edge == Edge::Bottom);
    CHECK(rig.recognizer.candidate() == Edge::None);  // decided
    CHECK(rig.feed(true, 205, 200));
    CHECK_EQ(rig.last.delta().x, 5);
    CHECK_EQ(rig.last.delta().y, -96);
    CHECK(rig.feed(false, 205, 200));
    CHECK_EQ(rig.log, std::string("BME"));
    CHECK_EQ(rig.asked.size(), size_t{1});
    // The next contact starts clean.
    CHECK(!rig.feed(true, 200, 150));
    CHECK(rig.recognizer.candidate() == Edge::None);
    CHECK(!rig.feed(true, 200, 100));
    CHECK(!rig.feed(false, 200, 100));
    CHECK_EQ(rig.log, std::string("BME"));
}

TEST(shell_edge_each_edge_has_its_direction) {
    Rig left;
    left.feed(true, 4, 150);
    CHECK(left.feed(true, 30, 152));
    CHECK(left.last.edge == Edge::Left);

    Rig top;
    top.feed(true, 340, 5);
    CHECK(top.feed(true, 340, 40));
    CHECK(top.last.edge == Edge::TopRight);

    // Towards the edge instead of away from it is nothing.
    Rig down;
    down.feed(true, 200, 286);
    CHECK(!down.feed(true, 200, 299));
    CHECK(down.log.empty());
}

TEST(shell_edge_scroll_along_the_edge_is_left_alone) {
    Rig rig;
    rig.feed(true, 100, 292);
    CHECK(!rig.feed(true, 130, 290));  // sideways along the bottom
    CHECK(rig.recognizer.candidate() == Edge::None);
    CHECK(!rig.feed(true, 130, 200));  // too late to become the gesture
    CHECK(!rig.feed(false, 130, 200));
    CHECK(rig.log.empty());
    CHECK(rig.asked.empty());

    // A vertical scroll that starts in the left strip.
    Rig list;
    list.feed(true, 8, 150);
    CHECK(!list.feed(true, 10, 120));
    CHECK(!list.feed(true, 60, 100));
    CHECK(list.log.empty());
}

TEST(shell_edge_lower_left_corner_is_back_or_home) {
    // Above the home indicator's strip the corner is in both: rightwards is Back...
    Rig back;
    back.feed(true, 8, 275);
    CHECK(back.feed(true, 30, 276));
    CHECK(back.last.edge == Edge::Left);
    // A first sample that wobbles upwards does not make it Home.
    Rig wobble;
    wobble.feed(true, 8, 275);
    CHECK(!wobble.feed(true, 8, 274));
    CHECK(wobble.feed(true, 30, 276));
    CHECK(wobble.last.edge == Edge::Left);
    // ...and upwards is Home.
    Rig home;
    home.feed(true, 8, 275);
    CHECK(home.feed(true, 10, 262));
    CHECK(home.last.edge == Edge::Bottom);
    // Higher up the left strip, upwards is a scroll beside it.
    Rig list;
    list.feed(true, 8, 200);
    CHECK(!list.feed(true, 10, 180));
    CHECK(list.log.empty());
}

TEST(shell_edge_refused_gesture_stays_with_the_views) {
    Rig rig;
    rig.allow = false;
    rig.feed(true, 4, 150);
    CHECK(!rig.feed(true, 40, 150));
    CHECK(!rig.feed(true, 120, 150));
    CHECK(!rig.feed(false, 120, 150));
    CHECK(rig.log.empty());
    CHECK_EQ(rig.asked.size(), size_t{1});  // asked once, not at every sample
}

TEST(shell_edge_abandoned_contact_does_not_begin) {
    Rig rig;
    rig.feed(true, 200, 294);
    rig.recognizer.abandon();  // it became a long press
    CHECK(!rig.feed(true, 200, 200));
    CHECK(!rig.feed(false, 200, 200));
    CHECK(rig.log.empty());
}

TEST(shell_edge_velocity) {
    // A flick: 10 px every 10 ms is 1000 px/s upwards.
    Rig flick;
    flick.feed(true, 200, 296);
    for (int y = 286; y >= 196; y -= 10) flick.feed(true, 200, y);
    flick.feed(false, 200, 196);
    CHECK(flick.last.phase == EdgePan::Phase::End);
    CHECK(flick.last.vy < -700 && flick.last.vy > -1100);
    CHECK(flick.last.vx > -1 && flick.last.vx < 1);

    // The same travel, then the finger rests: a panel that keeps reporting the point...
    Rig rest;
    rest.feed(true, 200, 296);
    for (int y = 286; y >= 196; y -= 10) rest.feed(true, 200, y);
    for (int i = 0; i < 20; ++i) rest.feed(true, 200, 196);
    rest.feed(false, 200, 196);
    CHECK(rest.last.vy > -5);

    // ...and one that goes quiet until the lift.
    Rig quiet;
    quiet.feed(true, 200, 296);
    for (int y = 286; y >= 196; y -= 10) quiet.feed(true, 200, y);
    quiet.feed(false, 200, 196, 250);
    CHECK(quiet.last.vy > -5);
    CHECK_EQ(quiet.last.delta().y, -100);
}

TEST(shell_pan_completes) {
    // Far enough, at rest.
    CHECK(panCompletes(100, 0, 300, 0.25f));
    CHECK(!panCompletes(60, 0, 300, 0.25f));
    // A flick forwards completes from anywhere; thrown back, it never does.
    CHECK(panCompletes(20, 400, 300, 0.25f));
    CHECK(!panCompletes(250, -400, 300, 0.25f));
    // Slow drift back does not undo a long pull.
    CHECK(panCompletes(250, -100, 300, 0.25f));
    // Defaults: 30 % and 300 px/s.
    CHECK(!panCompletes(89, 299, 300));
    CHECK(panCompletes(91, 0, 300));
    CHECK(panCompletes(0, 300, 300));
}
