#include "ui/controls/choice_list.h"

#include "ui/controls/control_metrics.h"
#include "ui/controls/draw_util.h"

namespace ui {

core::Rect ChoiceList::cellRect(int index) const {
    int n = std::max<int>(1, static_cast<int>(items.size()));
    if (horizontal) {
        int x0 = frame.w * index / n, x1 = frame.w * (index + 1) / n;
        return {x0, 0, x1 - x0, frame.h};
    }
    int y0 = frame.h * index / n, y1 = frame.h * (index + 1) / n;
    return {0, y0, frame.w, y1 - y0};
}

int ChoiceList::cellAt(core::Point p) const {
    for (int i = 0; i < static_cast<int>(items.size()); ++i) {
        if (cellRect(i).contains(p)) return i;
    }
    return -1;
}

void ChoiceList::touch(const TouchEvent& e) {
    using Phase = TouchEvent::Phase;
    int over = cellAt(e.pos);
    switch (e.phase) {
        case Phase::Down:
            pressed_ = over;
            if (over >= 0) press_.press();
            break;
        case Phase::Move:
            // The highlight follows the finger across cells, as in an iOS alert.
            if (over == pressed_) return;
            pressed_ = over;
            if (over >= 0) {
                press_.press();
            } else {
                press_.cancel();
            }
            break;
        case Phase::Cancel:
            press_.cancel();
            break;
        case Phase::Up:
            if (pressed_ < 0 || over != pressed_) {
                press_.cancel();
                break;
            }
            press_.release();
            invalidate();
            feedback(Feedback::Tap);
            if (auto pick = onPick) pick(over);
            return;
    }
    invalidate();
}

void ChoiceList::draw(gfx::Canvas& c) {
    gfx::Paint rule = gfx::Paint::tone(metrics::kHairlineTone);
    if (topRule) c.hline(0, 0, frame.w, rule);
    for (int i = 0; i < static_cast<int>(items.size()); ++i) {
        core::Rect cell = cellRect(i);
        if (i > 0 && horizontal) c.vline(cell.x, 0, frame.h, rule);
        if (i > 0 && !horizontal) c.hline(0, cell.y, frame.w, rule);
        draw::text(c, cell.inset(8, 0), items[i].label, *items[i].font, gfx::Align::Center);
    }
    if (pressed_ < 0 || !press_.active()) return;
    c.save();
    c.clip(cellRect(pressed_));
    c.fillRoundRect(card.inset(1), metrics::innerRadius(cardRadius, 1), gfx::Paint::invert());
    c.restore();
}

}  // namespace ui
