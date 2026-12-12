#include "ui/controls/slider.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "ui/motion.h"

namespace ui {

namespace {
constexpr int kKnob = metrics::kSliderKnob;
}

Slider::Slider() {
    frame.h = metrics::kMinTouchTarget;
}

Slider::~Slider() {
    if (touched_ && onRelease) onRelease(false);
}

void Slider::setValue(float value) {
    value = std::clamp(value, 0.0f, 1.0f);
    if (value == value_) return;
    value_ = value;
    invalidate();
}

float Slider::valueAt(int x) const {
    int travel = frame.w - kKnob;
    if (travel <= 0) return 0;
    return std::clamp(static_cast<float>(x - kKnob / 2) / travel, 0.0f, 1.0f);
}

void Slider::change(float value) {
    float before = value_;
    setValue(value);
    if (value_ != before && onChange) onChange(value_);
}

View* Slider::hitTest(core::Point local) {
    if (hidden || !enabled) return nullptr;
    int grow = std::max(0, (metrics::kMinTouchTarget - frame.h + 1) / 2);
    return bounds().inset(0, -grow).contains(local) ? this : nullptr;
}

void Slider::touch(const TouchEvent& e) {
    using Phase = TouchEvent::Phase;
    switch (e.phase) {
        case Phase::Down:
            touched_ = true;
            dragging_ = false;
            dragBase_ = value_;
            break;
        case Phase::Move: {
            // The knob follows the finger's travel rather than jumping under it, so
            // a drag that starts beside the knob does not move it by surprise.
            if (!dragging_ && std::abs(e.delta().x) <= motion::kTouchSlop) return;
            dragging_ = true;
            int travel = std::max(1, frame.w - kKnob);
            change(dragBase_ + static_cast<float>(e.delta().x) / travel);
            return;
        }
        case Phase::Up:
            // A tap on the track moves the knob there.
            if (!dragging_) change(valueAt(e.pos.x));
            [[fallthrough]];
        case Phase::Cancel:
            touched_ = dragging_ = false;
            invalidate();
            if (onRelease) onRelease(e.phase == Phase::Up);
            return;
    }
    invalidate();
}

void Slider::draw(gfx::Canvas& c) {
    int track = metrics::kSliderTrack;
    int y = (frame.h - track) / 2;
    int knobX = static_cast<int>(std::lround(value_ * (frame.w - kKnob)));
    c.fillRoundRect({0, y, frame.w, track}, track / 2, gfx::Paint::tone(metrics::kSliderTrackTone));
    c.fillRoundRect({0, y, knobX + kKnob / 2, track}, track / 2, gfx::kInk);
    core::Rect knob{knobX, (frame.h - kKnob) / 2, kKnob, kKnob};
    // A paper ring keeps the knob's outline off the track; held, the knob is ink.
    c.fillRoundRect(knob.inset(-1), kKnob / 2 + 1, gfx::kPaper);
    if (touched_) {
        c.fillRoundRect(knob, kKnob / 2, gfx::kInk);
    } else {
        c.strokeRoundRect(knob, kKnob / 2, gfx::kInk, 2);
    }
}

LevelSlider::LevelSlider(const gfx::Bitmap* icon) : icon(icon) {}

LevelSlider::~LevelSlider() {
    if (touched_ && onRelease) onRelease(false);
}

void LevelSlider::setValue(float value) {
    value = std::clamp(value, 0.0f, 1.0f);
    if (value == value_) return;
    value_ = value;
    invalidate();
}

void LevelSlider::touch(const TouchEvent& e) {
    using Phase = TouchEvent::Phase;
    if (e.phase == Phase::Down) {
        touched_ = true;
        dragBase_ = value_;
        return;
    }
    if (e.phase == Phase::Move) {
        float before = value_;
        setValue(dragBase_ - static_cast<float>(e.delta().y) / std::max(1, frame.h));
        if (value_ != before && onChange) onChange(value_);
        return;
    }
    touched_ = false;
    if (onRelease) onRelease(e.phase == Phase::Up);
}

void LevelSlider::draw(gfx::Canvas& c) {
    core::Rect r = bounds();
    int radius = std::min(r.w / 2, metrics::kDockRadius);
    int level = static_cast<int>(std::lround(value_ * r.h));
    // An ink capsule with the part above the level hollowed out, so the fill keeps
    // the capsule's rounded ends at any value.
    c.fillRoundRect(r, radius, gfx::kInk);
    c.save();
    c.clip({0, 0, r.w, r.h - level});
    c.fillRoundRect(r.inset(1), metrics::innerRadius(radius, 1), gfx::kPaper);
    c.restore();
    if (icon == nullptr) return;
    // Inverting draws the icon in paper where the fill covers it and ink above.
    c.drawBitmap(*icon, (r.w - icon->width) / 2,
                 r.h - metrics::kLevelSliderIconInset - icon->height, gfx::Paint::invert());
}

}  // namespace ui
