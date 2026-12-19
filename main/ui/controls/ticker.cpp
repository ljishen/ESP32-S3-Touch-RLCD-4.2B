#include "ui/controls/ticker.h"

#include "hal/hal.h"

namespace ui {

void Ticker::arm() {
    due_.at(hal::millis() + period_);
}

void Ticker::start(uint32_t periodMs, bool repeat) {
    period_ = periodMs;
    repeat_ = repeat;
    watched_ = false;
    due_.onDue = [this] {
        if (watched_ && !seen_) return;
        seen_ = false;
        if (repeat_) arm();
        // Last: the callback may destroy this ticker. Called through a copy so that
        // replacing onTick from inside it is safe too.
        if (auto tick = onTick) tick();
    };
    arm();
}

void Ticker::runWhileTicked(uint32_t periodMs) {
    seen_ = true;
    if (running()) return;
    start(periodMs);
    watched_ = true;
}

}  // namespace ui
