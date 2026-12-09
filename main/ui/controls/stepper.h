// Stepper: a capsule split into minus and plus. Holding a half repeats.
#pragma once

#include <functional>

#include "ui/animation.h"
#include "ui/controls/control_metrics.h"
#include "ui/controls/ticker.h"
#include "ui/view.h"

namespace ui {

class Stepper : public View {
public:
    Stepper();

    int minimum = 0;
    int maximum = 10;
    int step = 1;
    int value() const { return value_; }
    void setValue(int value);  // clamped; does not call onChange
    std::function<void(int)> onChange;

    View* hitTest(core::Point local) override;
    bool wantsTouch() const override { return true; }
    void touch(const TouchEvent& e) override;
    void draw(gfx::Canvas& c) override;

private:
    int value_ = 0;
    int held_ = 0;  // -1 minus, +1 plus, 0 none
    PressHighlight press_;
    Ticker repeat_;

    void bump();
};

}  // namespace ui
