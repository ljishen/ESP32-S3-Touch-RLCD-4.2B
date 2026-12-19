#include <cmath>
#include <memory>

#include "test.h"
#include "ui/animation.h"
#include "ui/motion.h"
#include "ui_test_util.h"

using uitest::run;
using uitest::settle;

TEST(ui_ease_endpoints_and_monotonic) {
    for (ui::Curve curve : {ui::Curve::Linear, ui::Curve::EaseIn, ui::Curve::EaseOut, ui::Curve::EaseInOut}) {
        CHECK_EQ(ui::ease(curve, 0.0f), 0.0f);
        CHECK_EQ(ui::ease(curve, 1.0f), 1.0f);
        float last = 0;
        for (int i = 1; i <= 50; ++i) {
            float v = ui::ease(curve, i / 50.0f);
            CHECK(v >= last);
            last = v;
        }
    }
    CHECK(ui::ease(ui::Curve::EaseOut, 0.5f) > 0.5f);
    CHECK(ui::ease(ui::Curve::EaseIn, 0.5f) < 0.5f);
}

TEST(ui_tween_reaches_exact_target_on_time) {
    ui::Animated a(10);
    int finished = 0;
    a.onFinish = [&] { ++finished; };
    a.animateTo(110, ui::Curve::EaseOut, 320);
    CHECK(a.running());
    CHECK(ui::animator::active());
    run(160);
    CHECK(a.value() > 60 && a.value() < 110);  // ease-out is past half way at half time
    run(140);
    CHECK(a.running());
    run(20);
    CHECK(!a.running());
    CHECK_EQ(a.value(), 110.0f);
    CHECK_EQ(finished, 1);
    CHECK(!ui::animator::active());
}

TEST(ui_tween_zero_duration_jumps) {
    ui::Animated a(0);
    int finished = 0;
    a.onFinish = [&] { ++finished; };
    a.animateTo(5, ui::Curve::Linear, 0);
    CHECK_EQ(a.value(), 5.0f);
    CHECK(!a.running());
    CHECK_EQ(finished, 1);
}

TEST(ui_set_stops_without_finish) {
    ui::Animated a(0);
    int finished = 0, updates = 0;
    a.onFinish = [&] { ++finished; };
    a.onUpdate = [&](float) { ++updates; };
    a.animateTo(100, ui::Curve::Linear, 200);
    run(100);
    a.set(7);
    CHECK(!a.running());
    CHECK_EQ(a.value(), 7.0f);
    run(200);
    CHECK_EQ(a.value(), 7.0f);
    CHECK_EQ(finished, 0);
    CHECK(updates > 0);
}

TEST(ui_spring_settles_exactly_within_time) {
    ui::Animated a(200);
    a.springTo(0, ui::motion::kSheetSpring, 0);
    float worstOvershoot = 0;
    uint32_t t = 0;
    for (; t < 2000 && a.running(); t += 20) {
        run(20);
        worstOvershoot = std::min(worstOvershoot, a.value());
    }
    CHECK(!a.running());
    CHECK_EQ(a.value(), 0.0f);
    CHECK(t <= 700);              // a "360 ms" spring is at rest well within 0.7 s
    CHECK(t >= 240);
    CHECK(worstOvershoot > -6);   // damping 0.86 barely overshoots
}

TEST(ui_spring_critical_does_not_overshoot_from_rest) {
    ui::Animated a(-80);
    a.springTo(0, ui::motion::kScrollSpring, 0);
    while (a.running()) {
        run(20);
        CHECK(a.value() <= 0.0f);
    }
    CHECK_EQ(a.value(), 0.0f);
}

TEST(ui_spring_retarget_keeps_velocity) {
    ui::Animated a(0);
    a.springTo(100, ui::motion::kSheetSpring, 0);
    run(100);
    float v = a.velocity();
    float at = a.value();
    CHECK(v > 0);
    a.springTo(-50, ui::motion::kSheetSpring);  // retarget mid-flight
    CHECK_EQ(a.velocity(), v);
    run(20);
    CHECK(a.value() > at);  // still carried forward by its speed before turning back
    CHECK(settle() <= 1000);
    CHECK_EQ(a.value(), -50.0f);
}

TEST(ui_spring_overdamped_and_unit_scale) {
    ui::Animated a(0);
    a.springTo(1, {0.3f, 1.5f, 0.002f}, 0);
    run(40);
    CHECK(a.running());  // a pixel-sized tolerance would have ended a 0..1 spring at once
    CHECK(settle() <= 2000);
    CHECK_EQ(a.value(), 1.0f);
}

TEST(ui_decay_distance_matches_projection) {
    ui::Animated a(0);
    a.decay(1000, ui::motion::kScrollDecayPerMs);
    float rest = ui::Animated::decayRest(0, 1000, ui::motion::kScrollDecayPerMs);
    CHECK(std::fabs(rest - 499.5f) < 1.0f);  // v / -ln(0.998), v in px/ms
    CHECK_EQ(a.target(), rest);
    float last = 0;
    while (a.running()) {
        run(20);
        CHECK(a.value() >= last);
        last = a.value();
    }
    CHECK(rest - a.value() < 4.0f);
    CHECK(a.value() <= rest);
}

TEST(ui_animation_destroyed_or_restarted_in_callbacks) {
    // Destroying an animation from another's callback, and from its own.
    auto victim = std::make_unique<ui::Animated>(0.0f);
    victim->animateTo(1, ui::Curve::Linear, 1000);
    auto self = std::make_unique<ui::Animated>(0.0f);
    self->onFinish = [&] { self.reset(); };
    ui::Animated killer(0);
    killer.onFinish = [&] { victim.reset(); };
    killer.animateTo(1, ui::Curve::Linear, 40);
    self->animateTo(1, ui::Curve::Linear, 60);
    // Restarting from onFinish chains animations.
    ui::Animated chain(0);
    int laps = 0;
    chain.onFinish = [&] {
        if (++laps < 3) {
            chain.set(0);
            chain.animateTo(1, ui::Curve::Linear, 40);
        }
    };
    chain.animateTo(1, ui::Curve::Linear, 40);
    run(400);
    CHECK(!victim);
    CHECK(!self);
    CHECK_EQ(laps, 3);
    CHECK(!ui::animator::active());
}

TEST(ui_ease_out_ms_starts_at_the_given_speed) {
    // The cubic starts at three times its average speed.
    CHECK_EQ(ui::easeOutMs(100, 1000, 50, 400), 300u);
    CHECK_EQ(ui::easeOutMs(-100, 1000, 50, 400), 300u);  // the way does not matter
    CHECK_EQ(ui::easeOutMs(100, 10000, 50, 400), 50u);    // at least minMs
    CHECK_EQ(ui::easeOutMs(100, 100, 50, 400), 400u);     // at most maxMs
    CHECK_EQ(ui::easeOutMs(100, 0, 50, 400), 400u);
    CHECK_EQ(ui::easeOutMs(100, -900, 50, 400), 400u);    // heading away
    CHECK_EQ(ui::easeOutMs(10, 0, 50, 20), 50u);          // minMs wins over maxMs
}

TEST(ui_press_highlight_lingers_after_release) {
    ui::PressHighlight press;
    CHECK(!press.active());
    press.press();
    CHECK(press.active());
    run(500);
    CHECK(press.active());
    press.release();
    CHECK(press.active());
    run(60);
    CHECK(press.active());
    run(40);
    CHECK(!press.active());
    press.press();
    press.cancel();
    CHECK(!press.active());
}

TEST(ui_deadline_runs_once_when_due_without_drawing) {
    ui::Deadline due;
    int ran = 0;
    due.onDue = [&] { ++ran; };
    CHECK_EQ(ui::animator::untilDueMs(hal::millis()), UINT32_MAX);
    due.at(hal::millis() + 100);
    CHECK(ui::animator::scheduled());
    CHECK(!ui::animator::active());  // a pending deadline is not a running animation
    CHECK_EQ(ui::animator::untilDueMs(hal::millis()), 100u);
    ui::clearScreenInvalid();
    run(80);
    CHECK_EQ(ran, 0);
    CHECK_EQ(ui::animator::untilDueMs(hal::millis()), 20u);
    run(20);
    CHECK_EQ(ran, 1);
    CHECK(!ui::screenInvalid());  // onDue invalidates what it changes, if anything
    CHECK(!due.pending());
    CHECK(!ui::animator::scheduled());
    run(200);
    CHECK_EQ(ran, 1);

    // Set again from its own callback: a repeat.
    due.onDue = [&] {
        if (++ran < 4) due.at(hal::millis() + 40);
    };
    due.at(hal::millis() + 40);
    run(400);
    CHECK_EQ(ran, 4);

    // Destroyed while pending: never runs, and nothing is left scheduled.
    auto gone = std::make_unique<ui::Deadline>();
    gone->onDue = [&] { ++ran; };
    gone->at(hal::millis() + 20);
    gone.reset();
    run(100);
    CHECK_EQ(ran, 4);
    CHECK(!ui::animator::scheduled());
}
