#include "ui/controls/ticker.h"

namespace ui {

void Ticker::arm() {
    phase_.set(0);
    phase_.animateTo(1, Curve::Linear, period_);
}

void Ticker::start(uint32_t periodMs, bool repeat) {
    period_ = periodMs;
    repeat_ = repeat;
    watched_ = false;
    phase_.onFinish = [this] {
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
