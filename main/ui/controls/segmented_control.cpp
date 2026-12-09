#include "ui/controls/segmented_control.h"

#include <algorithm>
#include <cmath>

#include "gfx/typography.h"
#include "ui/controls/draw_util.h"
#include "ui/motion.h"

namespace ui {

SegmentedControl::SegmentedControl(std::vector<std::string> segments)
    : segments_(std::move(segments)) {
    frame.h = metrics::kSegmentedHeight;
}

void SegmentedControl::setSegments(std::vector<std::string> segments) {
    segments_ = std::move(segments);
    select(std::clamp(selected_, 0, std::max(0, count() - 1)));
}

void SegmentedControl::select(int index, bool animated) {
    if (index < 0 || index >= count()) return;
    selected_ = index;
    if (animated) {
        pos_.animateTo(static_cast<float>(index), motion::kSelectCurve, motion::kSelectMs);
    } else {
        pos_.set(static_cast<float>(index));
    }
    invalidate();
}

int SegmentedControl::segmentAt(int x) const {
    if (count() == 0) return -1;
    return std::clamp(x * count() / std::max(1, frame.w), 0, count() - 1);
}

core::Rect SegmentedControl::segmentRect(float position) const {
    int inset = metrics::kSegmentedInset;
    float width = static_cast<float>(frame.w - 2 * inset) / std::max(1, count());
    int x0 = inset + static_cast<int>(std::lround(position * width));
    int x1 = inset + static_cast<int>(std::lround((position + 1) * width));
    return {x0, inset, x1 - x0, frame.h - 2 * inset};
}

View* SegmentedControl::hitTest(core::Point local) {
    if (hidden || !enabled) return nullptr;
    int grow = std::max(0, (metrics::kMinTouchTarget - frame.h + 1) / 2);
    return bounds().inset(0, -grow).contains(local) ? this : nullptr;
}

void SegmentedControl::touch(const TouchEvent& e) {
    // Selection follows the finger at once, as a press would: there is no separate
    // pressed look, the moving capsule is the feedback.
    if (e.phase != TouchEvent::Phase::Down) return;
    int index = segmentAt(e.pos.x);
    if (index < 0 || index == selected_) return;
    select(index, true);
    if (auto changed = onChange) changed(index);
}

void SegmentedControl::draw(gfx::Canvas& c) {
    core::Rect r = bounds();
    c.strokeRoundRect(r, r.h / 2, gfx::kInk);
    for (int i = 0; i < count(); ++i) {
        const gfx::Font& font = i == selected_ ? gfx::type::headline : gfx::type::body;
        draw::text(c, segmentRect(static_cast<float>(i)).inset(4, 0), segments_[i], font,
                   gfx::Align::Center);
    }
    if (count() == 0) return;
    // Inverting, not painting, the capsule turns the labels under it to paper,
    // also while it is half way between two segments.
    core::Rect sel = segmentRect(pos_.value());
    c.fillRoundRect(sel, metrics::innerRadius(r.h / 2, metrics::kSegmentedInset),
                    gfx::Paint::invert());
}

}  // namespace ui
