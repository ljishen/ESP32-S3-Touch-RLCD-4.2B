#include "ui/controls/control.h"

#include "ui/controls/control_metrics.h"

namespace ui {

core::Rect Control::hitRect() const {
    int dx = std::max(0, (metrics::kMinTouchTarget - frame.w + 1) / 2);
    int dy = std::max(0, (metrics::kMinTouchTarget - frame.h + 1) / 2);
    return bounds().inset(-dx, -dy);
}

View* Control::hitTest(core::Point local) {
    if (hidden || !enabled) return nullptr;
    return hitRect().contains(local) ? this : nullptr;
}

void Control::touch(const TouchEvent& e) {
    using Phase = TouchEvent::Phase;
    switch (e.phase) {
        case Phase::Down:
            inside_ = true;
            press_.press();
            break;
        case Phase::Move: {
            bool inside = hitRect().inset(-metrics::kPressSlop).contains(e.pos);
            if (inside == inside_) return;
            inside_ = inside;
            if (inside) {
                press_.press();
            } else {
                press_.cancel();
            }
            break;
        }
        case Phase::Up:
            if (!inside_) return;
            press_.release();
            invalidate();
            feedback(Feedback::Tap);
            if (auto tap = onTap) tap();
            return;
        case Phase::Cancel:
            inside_ = false;
            press_.cancel();
            break;
    }
    invalidate();
}

}  // namespace ui
