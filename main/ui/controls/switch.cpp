#include "ui/controls/switch.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "ui/motion.h"

namespace ui {

namespace {
constexpr int kInset = (metrics::kSwitchHeight - metrics::kSwitchKnob) / 2;
constexpr int kTravel = metrics::kSwitchWidth - metrics::kSwitchKnob - 2 * kInset;
}  // namespace

Switch::Switch(bool on) : pos_(on ? 1.0f : 0.0f), on_(on) {
    frame.w = metrics::kSwitchWidth;
    frame.h = metrics::kSwitchHeight;
}

void Switch::setOn(bool on, bool animated) {
    on_ = on;
    float target = on ? 1.0f : 0.0f;
    if (animated) {
        pos_.animateTo(target, motion::kSelectCurve, motion::kSelectMs);
    } else {
        pos_.set(target);
    }
    invalidate();
}

View* Switch::hitTest(core::Point local) {
    if (hidden || !enabled) return nullptr;
    int grow = (metrics::kMinTouchTarget - frame.h + 1) / 2;
    return bounds().inset(-grow / 2, -grow).contains(local) ? this : nullptr;
}

void Switch::touch(const TouchEvent& e) {
    using Phase = TouchEvent::Phase;
    switch (e.phase) {
        case Phase::Down:
            dragging_ = false;
            dragBase_ = pos_.value();
            return;
        case Phase::Move:
            if (!dragging_ && std::abs(e.delta().x) <= motion::kTouchSlop) return;
            dragging_ = true;
            pos_.set(std::clamp(dragBase_ + static_cast<float>(e.delta().x) / kTravel, 0.0f, 1.0f));
            invalidate();
            return;
        case Phase::Cancel:
            dragging_ = false;
            setOn(on_, true);
            return;
        case Phase::Up: {
            bool target = dragging_ ? pos_.value() > 0.5f : !on_;
            dragging_ = false;
            bool changed = target != on_;
            setOn(target, true);
            if (!changed) return;
            feedback(Feedback::Toggle);
            if (auto changedFn = onChange) changedFn(target);
            return;
        }
    }
}

void Switch::draw(gfx::Canvas& c) {
    core::Rect r = bounds();
    int radius = r.h / 2;
    gfx::Paint line = enabled ? gfx::kInk : gfx::Paint::tone(metrics::kDisabledTone);
    int knobX = kInset + static_cast<int>(std::lround(pos_.value() * kTravel));
    c.strokeRoundRect(r, radius, line);
    // Ink follows the knob from the left: off it is just a ring around the knob,
    // on it fills the capsule.
    c.fillRoundRect({0, 0, knobX + metrics::kSwitchKnob + kInset, r.h}, radius, line);
    c.fillRoundRect({knobX, kInset, metrics::kSwitchKnob, metrics::kSwitchKnob},
                    metrics::kSwitchKnob / 2, gfx::kPaper);
}

}  // namespace ui
