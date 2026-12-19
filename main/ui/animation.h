// Animated values and the global animator. An Animated registers itself with the
// animator while it runs; the UI loop steps the animator once per frame and every
// step invalidates the screen, so a running animation always produces frames.
#pragma once

#include <cstdint>
#include <functional>

namespace ui {

enum class Curve : uint8_t { Linear, EaseIn, EaseOut, EaseInOut };  // cubic

// Maps linear progress t in [0, 1] to eased progress.
float ease(Curve curve, float t);

// How long an EaseOut tween over `distance` runs when it starts at `speed`
// (distance per second, toward the target), so that a released drag goes on at
// the finger's pace instead of a fixed time. Clamped to [minMs, maxMs]; a speed
// of 0 or away from the target gives maxMs.
uint32_t easeOutMs(float distance, float speed, uint32_t minMs, uint32_t maxMs);

struct SpringParams {
    float response;          // seconds: the period of the undamped oscillation
    float damping;           // damping ratio: 1 = critical, below 1 overshoots
    float restDelta = 0.5f;  // done within this distance of the target, in value
                             // units; the default suits pixels, use ~0.002 for 0..1
};

// A float that can be set, tweened, sprung or left to coast. Not copyable; make it
// a member of the view it drives. Destroying it mid-flight is safe.
class Animated {
public:
    explicit Animated(float value = 0);
    ~Animated();
    Animated(const Animated&) = delete;
    Animated& operator=(const Animated&) = delete;

    float value() const { return value_; }
    float target() const { return target_; }      // where it will rest (decay: the projection)
    float velocity() const { return velocity_; }  // units per second; 0 when idle or tweening
    bool running() const { return mode_ != Mode::Idle; }

    // Jumps to v and stops. Calls onUpdate (if the value changed), never onFinish.
    void set(float v);
    // Stops where it is, without onFinish.
    void stop();
    // Tween from the current value. durationMs 0 jumps and finishes at once.
    void animateTo(float target, Curve curve, uint32_t durationMs);
    // Spring from the current value. The first form keeps the current velocity, so
    // retargeting mid-flight is smooth; the second starts with the given velocity
    // (a finger's release speed, in units per second).
    void springTo(float target, SpringParams params);
    void springTo(float target, SpringParams params, float initialVelocity);
    // Coasts from the current value: velocity (units/s) is multiplied by
    // `decayPerMs` every millisecond until it is negligible.
    void decay(float velocity, float decayPerMs);
    // Where decay() would come to rest from `from`.
    static float decayRest(float from, float velocity, float decayPerMs);

    // Called on every change of value, from set() and from the animator.
    std::function<void(float)> onUpdate;
    // Called once when a tween, spring or decay reaches its end by itself (not on
    // set(), stop() or a retarget). May start a new animation or destroy this object.
    std::function<void()> onFinish;

private:
    friend struct AnimatorAccess;
    enum class Mode : uint8_t { Idle, Tween, Spring, Decay };

    float value_;
    float target_;
    float velocity_ = 0;
    float from_ = 0;       // value when the current animation began
    float v0_ = 0;         // velocity when it began
    float duration_ = 0;   // tween, ms
    float decayPerMs_ = 0;
    SpringParams spring_{};
    uint32_t startMs_ = 0;
    Curve curve_ = Curve::Linear;
    Mode mode_ = Mode::Idle;
    bool registered_ = false;

    void begin(Mode mode);
    bool advance(uint32_t nowMs);  // true when finished
};

// Holds a control's pressed look: on immediately, and off kPressReleaseMs after
// release() so that a quick tap is still seen.
class PressHighlight {
public:
    void press();
    void release();
    void cancel();  // off at once
    bool active() const { return down_ || hold_.running(); }

private:
    bool down_ = false;
    Animated hold_;
};

// A callback at a set time, run on the UI thread by animator::step. Unlike an
// Animated it neither invalidates the screen nor counts as active(): the UI loop
// sleeps until it is due, and onDue invalidates what it changes. While one is
// pending the loop keeps the panel in its Active mode, as for an animation: what
// it changes is on screen, and Idle shows a frame up to a second late.
// Not copyable; destroying it cancels it.
class Deadline {
public:
    Deadline() = default;
    ~Deadline();
    Deadline(const Deadline&) = delete;
    Deadline& operator=(const Deadline&) = delete;

    // Runs onDue at the first step at or after dueMs (hal::millis() time),
    // in place of any time set before.
    void at(uint32_t dueMs);
    void cancel() { pending_ = false; }
    bool pending() const { return pending_; }

    // May set a new time or destroy this object.
    std::function<void()> onDue;

private:
    friend struct AnimatorAccess;
    uint32_t dueMs_ = 0;
    bool pending_ = false;
    bool registered_ = false;
};

namespace animator {
// Advances every running animation to nowMs (hal::millis()), then runs the
// Deadlines due by then. Returns true if an animation was running, in which case
// the screen has been invalidated.
bool step(uint32_t nowMs);
// True while at least one animation is running: the UI loop must keep its frame rate.
bool active();
// True while a Deadline is pending: the UI loop keeps the panel Active.
bool scheduled();
// Milliseconds from nowMs to the earliest pending Deadline (0 when overdue), or
// UINT32_MAX when none is pending.
uint32_t untilDueMs(uint32_t nowMs);
}  // namespace animator

}  // namespace ui
