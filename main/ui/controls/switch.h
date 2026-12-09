// Switch: a 42 x 24 capsule with a knob. Tap to toggle or drag the knob across.
#pragma once

#include <functional>

#include "ui/animation.h"
#include "ui/controls/control_metrics.h"
#include "ui/view.h"

namespace ui {

class Switch : public View {
public:
    explicit Switch(bool on = false);

    bool on() const { return on_; }
    // Does not call onChange: that reports what the user did.
    void setOn(bool on, bool animated = false);
    // Fired last in touch handling, so the handler may destroy the switch.
    std::function<void(bool)> onChange;

    View* hitTest(core::Point local) override;
    bool wantsTouch() const override { return true; }
    bool locksTouch() const override { return dragging_; }
    void touch(const TouchEvent& e) override;
    void draw(gfx::Canvas& c) override;

private:
    Animated pos_;  // knob position, 0 = off .. 1 = on
    float dragBase_ = 0;
    bool on_;
    bool dragging_ = false;
};

}  // namespace ui
