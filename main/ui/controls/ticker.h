// A repeating timer for controls. ui sits below sys, so it cannot use sys::every;
// a Ticker rides on an Animated instead, which also keeps the UI loop producing
// frames while it runs and follows the virtual clock in tests.
#pragma once

#include <cstdint>
#include <functional>

#include "ui/animation.h"

namespace ui {

class Ticker {
public:
    // May stop or restart the ticker, or destroy it.
    std::function<void()> onTick;

    // Calls onTick every periodMs, or once after it when `repeat` is false.
    void start(uint32_t periodMs, bool repeat = true);
    void stop() { phase_.stop(); }
    bool running() const { return phase_.running(); }

    // For indicators that should run only while on screen: call from View::tick().
    // Starts the ticker if needed; it stops by itself once a whole period passes
    // without another call, which is what happens when the view is hidden or removed.
    void runWhileTicked(uint32_t periodMs);

private:
    Animated phase_;
    uint32_t period_ = 0;
    bool repeat_ = true;
    bool watched_ = false;  // stops unless runWhileTicked() keeps being called
    bool seen_ = false;

    void arm();
};

}  // namespace ui
