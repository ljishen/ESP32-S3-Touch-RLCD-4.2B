// Helpers shared by the UI toolkit tests: virtual-time stepping and synthetic touches.
#pragma once

#include <cstdint>

#include "hal/hal.h"
#include "platform/host/host.h"
#include "ui/animation.h"
#include "ui/touch_dispatch.h"

namespace uitest {

// Runs the animator for `ms` of virtual time in 20 ms frames, like the UI loop.
inline void run(uint32_t ms) {
    for (uint32_t t = 0; t < ms; t += 20) {
        host::advance(20);
        ui::animator::step(hal::millis());
    }
}

// Runs until nothing animates; returns the time it took (capped at `limitMs`).
inline uint32_t settle(uint32_t limitMs = 10000) {
    uint32_t t = 0;
    for (; t < limitMs && ui::animator::active(); t += 20) run(20);
    return t;
}

// A finger on a dispatcher. Samples are 10 ms apart, as from the panel.
struct Finger {
    ui::TouchDispatcher& dispatcher;
    int x = 0;
    int y = 0;

    void sample(bool down) {
        dispatcher.feed({down, static_cast<int16_t>(x), static_cast<int16_t>(y), hal::millis()});
    }
    void down(int atX, int atY) {
        x = atX;
        y = atY;
        sample(true);
    }
    // Moves by (dx, dy) in `steps` equal samples.
    void move(int dx, int dy, int steps) {
        int x0 = x, y0 = y;
        for (int i = 1; i <= steps; ++i) {
            host::advance(10);
            ui::animator::step(hal::millis());
            x = x0 + dx * i / steps;
            y = y0 + dy * i / steps;
            sample(true);
        }
    }
    void up() {
        host::advance(10);
        sample(false);
    }
    void rest(uint32_t ms) {
        host::advance(ms);
        sample(true);
    }
};

}  // namespace uitest
