// Turns raw touch samples into TouchEvents for a view tree: one finger, hit test
// on Down, velocity, stealing by ancestors, coordinate conversion.
#pragma once

#include <functional>

#include "hal/hal.h"
#include "ui/view.h"

namespace ui {

// Smoothed finger velocity from touch samples, px/s (time constant about 30 ms).
// The dispatcher and the shell's edge gestures share it, so they agree on what a
// flick is.
class VelocityTracker {
public:
    // The finger went down at `p`.
    void start(core::Point p, uint32_t timeMs);
    // A sample while down. One with the same timestamp as the last is skipped, so
    // its travel counts with the next one.
    void add(core::Point p, uint32_t timeMs);
    // The lift sample. A finger that stopped before it lifted is not flicking,
    // whether the panel kept reporting the resting point or went quiet.
    void lift(core::Point p, uint32_t timeMs);

    float vx() const { return vx_; }
    float vy() const { return vy_; }
    core::Point last() const { return last_; }  // the last sample counted
    uint32_t lastMs() const { return lastMs_; }

private:
    core::Point last_;
    uint32_t lastMs_ = 0;
    float vx_ = 0;
    float vy_ = 0;
};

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
    float velocityX() const { return velocity_.vx(); }
    float velocityY() const { return velocity_.vy(); }

private:
    ViewRef root_;
    ViewRef target_;
    core::Point start_;     // screen coordinates
    VelocityTracker velocity_;
    uint32_t downMs_ = 0;
    bool down_ = false;
    bool ignoring_ = false;  // contact was claimed or cancelled; wait for it to lift

    TouchEvent eventFor(const View* view, TouchEvent::Phase phase, core::Point screen,
                        uint32_t timeMs) const;
    void deliver(TouchEvent::Phase phase, core::Point screen, uint32_t timeMs);
    void offerSteal(TouchEvent::Phase phase, core::Point screen, uint32_t timeMs);
};

}  // namespace ui
