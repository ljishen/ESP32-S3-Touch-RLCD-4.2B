#include "ui/controls/progress.h"

#include <algorithm>
#include <cmath>

#include "ui/controls/draw_util.h"

namespace ui {

PageDots::PageDots(int count) : count_(count) {
    frame.h = metrics::kPageDot;
}

void PageDots::setCount(int count) {
    if (count == count_) return;
    count_ = count;
    invalidate();
}

void PageDots::setCurrent(int current) {
    if (current == current_) return;
    current_ = current;
    invalidate();
}

void PageDots::draw(gfx::Canvas& c) {
    int d = metrics::kPageDot;
    int width = (count_ - 1) * metrics::kPageDotPitch + d;
    int x = (frame.w - width) / 2, y = (frame.h - d) / 2;
    for (int i = 0; i < count_; ++i, x += metrics::kPageDotPitch) {
        if (i == current_) {
            c.fillRoundRect({x, y, d, d}, d / 2, gfx::kInk);
        } else {
            c.strokeRoundRect({x, y, d, d}, d / 2, gfx::kInk);
        }
    }
}

ProgressBar::ProgressBar() {
    frame.h = metrics::kSliderTrack;
}

void ProgressBar::setValue(float value) {
    value = std::clamp(value, 0.0f, 1.0f);
    if (value == value_) return;
    value_ = value;
    invalidate();
}

void ProgressBar::draw(gfx::Canvas& c) {
    int track = metrics::kSliderTrack;
    int y = (frame.h - track) / 2;
    c.fillRoundRect({0, y, frame.w, track}, track / 2, gfx::Paint::tone(metrics::kSliderTrackTone));
    int filled = static_cast<int>(std::lround(value_ * frame.w));
    // Below the track's height a capsule cannot be drawn; show nothing until then.
    if (filled >= track) c.fillRoundRect({0, y, filled, track}, track / 2, gfx::kInk);
}

void ProgressRing::setValue(float value) {
    value = std::clamp(value, 0.0f, 1.0f);
    if (value == value_) return;
    value_ = value;
    invalidate();
}

void ProgressRing::setText(std::string text) {
    if (text == text_) return;
    text_ = std::move(text);
    invalidate();
}

void ProgressRing::draw(gfx::Canvas& c) {
    float cx = frame.w / 2.0f, cy = frame.h / 2.0f;
    float radius = std::min(frame.w, frame.h) / 2.0f - thickness / 2.0f;
    // The track is a thin dotted circle on the centre line, so the ink arc reads
    // as the only solid thing.
    c.strokeCircle(cx, cy, radius + 0.5f, gfx::Paint::tone(metrics::kHairlineTone), 1);
    if (value_ > 0) c.arc(cx, cy, radius, thickness, 0, value_ * 360.0f, gfx::kInk, roundCaps);
    if (!text_.empty()) draw::text(c, bounds(), text_, *font, gfx::Align::Center);
}

StopRing::StopRing() {
    frame.w = frame.h = metrics::kRowButtonHeight;
}

void StopRing::setValue(float value) {
    value = std::clamp(value, 0.0f, 1.0f);
    if (value == value_) return;
    value_ = value;
    invalidate();
}

void StopRing::draw(gfx::Canvas& c) {
    constexpr float kThickness = 3;
    constexpr int kStop = 8;
    float cx = frame.w / 2.0f, cy = frame.h / 2.0f;
    float radius = std::min(frame.w, frame.h) / 2.0f - kThickness / 2.0f - 1;
    c.strokeCircle(cx, cy, radius + 0.5f, gfx::Paint::tone(metrics::kHairlineTone), 1);
    if (value_ > 0) c.arc(cx, cy, radius, kThickness, 0, value_ * 360.0f, gfx::kInk, false);
    c.fillRect({(frame.w - kStop) / 2, (frame.h - kStop) / 2, kStop, kStop});
    if (pressed()) c.fillCircle(cx, cy, std::min(frame.w, frame.h) / 2.0f, gfx::Paint::invert());
}

Spinner::Spinner() {
    frame.w = frame.h = metrics::kRefreshSpinnerSize;
    ticker_.onTick = [this] {
        phase_ = (phase_ + 1) % 8;
        invalidate();
    };
}

void Spinner::tick(uint32_t) {
    ticker_.runWhileTicked(100);
}

void Spinner::draw(gfx::Canvas& c) {
    float cx = frame.w / 2.0f, cy = frame.h / 2.0f;
    float outer = std::min(frame.w, frame.h) / 2.0f - 1.0f;
    for (int i = 0; i < 8; ++i) {
        // Without greys the tail is told by length: the head and the two spokes
        // behind it are full length, the rest are stubs at the rim.
        int age = (phase_ - i + 8) % 8;
        float inner = age < 3 ? outer * 0.45f : outer * 0.8f;
        float a = static_cast<float>(i) * 0.785398f;
        float dx = std::sin(a), dy = -std::cos(a);
        c.line(cx + dx * inner, cy + dy * inner, cx + dx * outer, cy + dy * outer, gfx::kInk, 2.0f);
    }
}

}  // namespace ui
