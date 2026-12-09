// Turns raw touch samples into TouchEvents for a view tree: one finger, hit test
// on Down, velocity, stealing by ancestors, coordinate conversion.
#pragma once

#include <functional>

#include "hal/hal.h"
#include "ui/view.h"

namespace ui {

class TouchDispatcher {
public:
    explicit TouchDispatcher(View* root = nullptr) : root_(root) {}

    void setRoot(View* root);
    // Seen before the views: return true to consume the sample (system edge
    // gestures). When a sample is consumed mid-gesture the tracking view gets
    // Cancel, and the views see nothing more of this contact.
    std::function<bool(const hal::touch::Sample&)> preFilter;

    void feed(const hal::touch::Sample& sample);
    // Sends Cancel to the tracking view and ignores the rest of this contact.
    void cancel();

    bool touching() const { return down_; }   // a finger is on the panel
    View* target() const { return target_.get(); }
    // Smoothed finger velocity, px/s (time constant about 30 ms).
    float velocityX() const { return vx_; }
    float velocityY() const { return vy_; }

private:
    ViewRef root_;
    ViewRef target_;
    core::Point start_;     // screen coordinates
    core::Point last_;
    uint32_t downMs_ = 0;
    uint32_t lastMs_ = 0;
    float vx_ = 0;
    float vy_ = 0;
    bool down_ = false;
    bool ignoring_ = false;  // contact was claimed or cancelled; wait for it to lift

    TouchEvent eventFor(const View* view, TouchEvent::Phase phase, core::Point screen,
                        uint32_t timeMs) const;
    void deliver(TouchEvent::Phase phase, core::Point screen, uint32_t timeMs);
    void offerSteal(TouchEvent::Phase phase, core::Point screen, uint32_t timeMs);
    void track(core::Point screen, uint32_t timeMs);
};

}  // namespace ui
