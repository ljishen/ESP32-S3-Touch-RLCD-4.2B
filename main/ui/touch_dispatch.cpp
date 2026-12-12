#include "ui/touch_dispatch.h"

#include <cmath>

namespace ui {

namespace {

// Time constant of the velocity filter: about the last 60 ms carry weight.
constexpr float kVelocityTauMs = 30.0f;
// A panel reports the lift one sample period after the last movement; only a
// longer pause than this counts as the finger having stopped before lifting.
constexpr uint32_t kLiftGraceMs = 20;

}  // namespace

void VelocityTracker::start(core::Point p, uint32_t timeMs) {
    last_ = p;
    lastMs_ = timeMs;
    vx_ = vy_ = 0;
}

void VelocityTracker::add(core::Point p, uint32_t timeMs) {
    uint32_t dt = timeMs - lastMs_;
    if (dt == 0) return;
    float blend = 1.0f - std::exp(-static_cast<float>(dt) / kVelocityTauMs);
    vx_ += blend * (static_cast<float>(p.x - last_.x) * 1000.0f / dt - vx_);
    vy_ += blend * (static_cast<float>(p.y - last_.y) * 1000.0f / dt - vy_);
    last_ = p;
    lastMs_ = timeMs;
}

void VelocityTracker::lift(core::Point p, uint32_t timeMs) {
    if (p != last_) {
        add(p, timeMs);
    } else if (timeMs - lastMs_ > kLiftGraceMs) {
        float keep = std::exp(-static_cast<float>(timeMs - lastMs_ - kLiftGraceMs) / kVelocityTauMs);
        vx_ *= keep;
        vy_ *= keep;
    }
}

void TouchDispatcher::setRoot(View* root) {
    cancel();
    root_ = root;
}

TouchEvent TouchDispatcher::eventFor(const View* view, TouchEvent::Phase phase,
                                     core::Point screen, uint32_t timeMs) const {
    TouchEvent e;
    e.phase = phase;
    e.pos = view->fromScreen(screen);
    e.start = view->fromScreen(start_);
    e.vx = velocity_.vx();
    e.vy = velocity_.vy();
    e.timeMs = timeMs;
    e.downTimeMs = downMs_;
    return e;
}

void TouchDispatcher::deliver(TouchEvent::Phase phase, core::Point screen, uint32_t timeMs) {
    if (View* target = target_.get()) target->touch(eventFor(target, phase, screen, timeMs));
}

void TouchDispatcher::offerSteal(TouchEvent::Phase phase, core::Point screen, uint32_t timeMs) {
    View* target = target_.get();
    if (target == nullptr || target->locksTouch()) return;
    for (View* a = target->parent(); a != nullptr; a = a->parent()) {
        if (!a->shouldSteal(eventFor(a, phase, screen, timeMs))) continue;
        // On Down the target has seen nothing yet, so there is nothing to cancel.
        if (phase != TouchEvent::Phase::Down) deliver(TouchEvent::Phase::Cancel, screen, timeMs);
        target_ = a;
        if (phase != TouchEvent::Phase::Down) deliver(phase, screen, timeMs);
        return;
    }
}

void TouchDispatcher::cancel() {
    if (down_ && !ignoring_) deliver(TouchEvent::Phase::Cancel, velocity_.last(), velocity_.lastMs());
    target_ = nullptr;
    ignoring_ = down_;
}

void TouchDispatcher::feed(const hal::touch::Sample& sample) {
    if (preFilter && preFilter(sample)) {
        cancel();
        ignoring_ = true;
    }
    core::Point pos{sample.x, sample.y};

    if (!sample.down) {
        if (down_ && !ignoring_) {
            velocity_.lift(pos, sample.timeMs);
            deliver(TouchEvent::Phase::Up, pos, sample.timeMs);
        }
        down_ = false;
        ignoring_ = false;
        target_ = nullptr;
        return;
    }

    if (ignoring_) {
        down_ = true;
        return;
    }

    if (!down_) {
        down_ = true;
        start_ = pos;
        downMs_ = sample.timeMs;
        velocity_.start(pos, sample.timeMs);
        View* root = root_.get();
        if (root == nullptr) return;
        root->layoutIfNeeded();
        target_ = root->hitTest(root->fromScreen(pos));
        offerSteal(TouchEvent::Phase::Down, pos, sample.timeMs);
        deliver(TouchEvent::Phase::Down, pos, sample.timeMs);
        return;
    }

    // A resting finger keeps reporting the same point: let the velocity decay
    // but do not bother the view.
    bool moved = pos != velocity_.last();
    velocity_.add(pos, sample.timeMs);
    if (!moved) return;
    deliver(TouchEvent::Phase::Move, pos, sample.timeMs);
    offerSteal(TouchEvent::Phase::Move, pos, sample.timeMs);
}

}  // namespace ui
