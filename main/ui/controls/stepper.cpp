#include "ui/controls/stepper.h"

#include <algorithm>

#include "ui/controls/draw_util.h"
#include "ui/motion.h"

namespace ui {

namespace {
constexpr uint32_t kRepeatMs = 120;
constexpr int kGlyph = 12;
}  // namespace

Stepper::Stepper() {
    frame.w = metrics::kStepperWidth;
    frame.h = metrics::kStepperHeight;
    repeat_.onTick = [this] {
        // The first tick is the long-press delay; after it the value runs.
        repeat_.start(kRepeatMs);
        bump();
    };
}

void Stepper::setValue(int value) {
    value = std::clamp(value, minimum, maximum);
    if (value == value_) return;
    value_ = value;
    invalidate();
}

void Stepper::bump() {
    int before = value_;
    setValue(value_ + held_ * step);
    if (value_ != before && onChange) onChange(value_);
}

View* Stepper::hitTest(core::Point local) {
    if (hidden || !enabled) return nullptr;
    int grow = std::max(0, (metrics::kMinTouchTarget - frame.h + 1) / 2);
    return bounds().inset(0, -grow).contains(local) ? this : nullptr;
}

void Stepper::touch(const TouchEvent& e) {
    using Phase = TouchEvent::Phase;
    if (e.phase == Phase::Down) {
        held_ = e.pos.x < frame.w / 2 ? -1 : 1;
        press_.press();
        repeat_.start(motion::kLongPressMs);
        feedback(Feedback::Tap);
        bump();
    } else if (e.phase == Phase::Up || e.phase == Phase::Cancel) {
        repeat_.stop();
        press_.release();
    }
    invalidate();
}

void Stepper::draw(gfx::Canvas& c) {
    core::Rect r = bounds();
    int half = r.w / 2;
    c.strokeRoundRect(r, r.h / 2, gfx::kInk);
    c.vline(half, 6, r.h - 12, gfx::Paint::tone(metrics::kHairlineTone));
    core::Rect minusBox{(half - kGlyph) / 2 + 1, (r.h - kGlyph) / 2, kGlyph, kGlyph};
    draw::minus(c, minusBox);
    draw::plus(c, minusBox.offset(half - 2, 0));
    if (!press_.active()) return;
    // Invert the held half inside the capsule's own shape.
    c.save();
    c.clip(held_ < 0 ? core::Rect{0, 0, half, r.h} : core::Rect{half, 0, r.w - half, r.h});
    c.fillRoundRect(r.inset(1), r.h / 2 - 1, gfx::Paint::invert());
    c.restore();
}

}  // namespace ui
