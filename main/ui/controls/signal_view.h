// SignalView: a Wi-Fi network's signal strength and lock, the trailing accessory
// of a network row (Settings, first-boot setup).
#pragma once

#include "ui/view.h"

namespace ui {

class SignalView : public View {
public:
    // `bars` 1..3 (clamped).
    SignalView(int bars, bool secured) : View({0, 0, 34, 16}), bars_(bars), secured_(secured) {}
    void draw(gfx::Canvas& c) override;

private:
    int bars_;
    bool secured_;
};

}  // namespace ui
