// Control: the press behaviour every tappable control shares. It highlights on
// touch-down, follows the finger out of and back into its bounds, fires onTap on
// release inside, and lets go when a scroll view takes the gesture.
#pragma once

#include <functional>

#include "ui/animation.h"
#include "ui/view.h"

namespace ui {

class Control : public View {
public:
    // Fired last in touch handling, so the handler may destroy the control.
    std::function<void()> onTap;

    bool pressed() const { return press_.active(); }

    // Touches up to metrics::kMinTouchTarget count even when the control is drawn
    // smaller: the hit area grows, the drawing does not.
    View* hitTest(core::Point local) override;
    bool wantsTouch() const override { return true; }
    void touch(const TouchEvent& e) override;

protected:
    core::Rect hitRect() const;

private:
    PressHighlight press_;
    bool inside_ = false;
};

}  // namespace ui
