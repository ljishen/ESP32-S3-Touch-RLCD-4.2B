// Shared by the control tests: a 400 x 300 root with a dispatcher and a finger,
// and virtual time that also ticks the tree, as the UI loop does.
#pragma once

#include "ui/view.h"
#include "ui_test_util.h"

namespace uitest {

struct Stage {
    ui::View root{core::Rect{0, 0, 400, 300}};
    ui::TouchDispatcher dispatcher{&root};
    Finger finger{dispatcher};

    // Layout can cascade (a list sizes its scroll view), so run it to a fixed point.
    void layout() {
        for (int i = 0; i < 3; ++i) root.layoutIfNeeded();
    }
    void tap(int x, int y) {
        finger.down(x, y);
        finger.up();
    }
    void tap(core::Point p) { tap(p.x, p.y); }
    void drag(int x, int y, int dx, int dy, int steps = 10) {
        finger.down(x, y);
        finger.move(dx, dy, steps);
        rest(100);  // stop before lifting: no fling
        finger.up();
    }
    // Lets `ms` pass in 20 ms frames: animations, then tick(), then layout.
    void rest(uint32_t ms) {
        for (uint32_t t = 0; t < ms; t += 20) {
            host::advance(20);
            ui::animator::step(hal::millis());
            root.tickTree(hal::millis());
            layout();
        }
    }
    void settle() {
        for (int i = 0; i < 500 && ui::animator::active(); ++i) rest(20);
    }
};

inline core::Point centre(core::Rect r) {
    return {r.midX(), r.midY()};
}

}  // namespace uitest
