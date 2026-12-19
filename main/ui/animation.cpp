#include "ui/animation.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "hal/hal.h"
#include "ui/motion.h"
#include "ui/view.h"

namespace ui {

namespace {

// Running animations. A slot is nulled when its Animated is destroyed, so the
// list stays valid while callbacks delete or start animations during a step.
std::vector<Animated*>& liveList() {
    static std::vector<Animated*> list;
    return list;
}

// Deadlines that have been set, nulled like liveList's slots when destroyed.
std::vector<Deadline*>& deadlineList() {
    static std::vector<Deadline*> list;
    return list;
}

// Signed, so that a time set just before hal::millis() wraps still counts as due.
int32_t overdueMs(uint32_t dueMs, uint32_t nowMs) {
    return static_cast<int32_t>(nowMs - dueMs);
}

// A decay stops when it is slower than this, in units per second.
constexpr float kDecayRestSpeed = 6.0f;

}  // namespace

uint32_t easeOutMs(float distance, float speed, uint32_t minMs, uint32_t maxMs) {
    maxMs = std::max(minMs, maxMs);
    if (speed <= 0) return maxMs;
    // The cubic starts at three times its average speed.
    float ms = 3000.0f * std::fabs(distance) / speed;
    return static_cast<uint32_t>(std::clamp(ms, static_cast<float>(minMs), static_cast<float>(maxMs)));
}

float ease(Curve curve, float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    switch (curve) {
        case Curve::Linear:
            return t;
        case Curve::EaseIn:
            return t * t * t;
        case Curve::EaseOut: {
            float u = 1 - t;
            return 1 - u * u * u;
        }
        case Curve::EaseInOut: {
            if (t < 0.5f) return 4 * t * t * t;
            float u = 2 - 2 * t;
            return 1 - u * u * u / 2;
        }
    }
    return t;
}

Animated::Animated(float value) : value_(value), target_(value) {}

Animated::~Animated() {
    if (!registered_) return;
    auto& list = liveList();
    auto it = std::find(list.begin(), list.end(), this);
    if (it != list.end()) *it = nullptr;
}

void Animated::begin(Mode mode) {
    mode_ = mode;
    from_ = value_;
    startMs_ = hal::millis();
    if (!registered_) {
        registered_ = true;
        liveList().push_back(this);
    }
    invalidateScreen();
}

void Animated::set(float v) {
    mode_ = Mode::Idle;
    velocity_ = 0;
    target_ = v;
    if (v == value_) return;
    value_ = v;
    invalidateScreen();
    if (onUpdate) onUpdate(v);
}

void Animated::stop() {
    mode_ = Mode::Idle;
    velocity_ = 0;
    target_ = value_;
}

void Animated::animateTo(float target, Curve curve, uint32_t durationMs) {
    target_ = target;
    if (durationMs == 0) {
        set(target);
        if (onFinish) {
            auto finish = onFinish;  // the callback may destroy this object
            finish();
        }
        return;
    }
    curve_ = curve;
    duration_ = static_cast<float>(durationMs);
    velocity_ = 0;
    begin(Mode::Tween);
}

void Animated::springTo(float target, SpringParams params) {
    springTo(target, params, velocity_);
}

void Animated::springTo(float target, SpringParams params, float initialVelocity) {
    target_ = target;
    spring_ = params;
    v0_ = initialVelocity;
    velocity_ = initialVelocity;
    begin(Mode::Spring);
}

void Animated::decay(float velocity, float decayPerMs) {
    decayPerMs_ = decayPerMs;
    v0_ = velocity;
    velocity_ = velocity;
    target_ = decayRest(value_, velocity, decayPerMs);
    begin(Mode::Decay);
}

float Animated::decayRest(float from, float velocity, float decayPerMs) {
    // Integral of v0 * d^t over t in ms, with v0 in units per second.
    return from + velocity / 1000.0f / -std::log(decayPerMs);
}

bool Animated::advance(uint32_t nowMs) {
    float t = static_cast<float>(nowMs - startMs_);  // ms; unsigned difference survives the wrap
    switch (mode_) {
        case Mode::Idle:
            return false;
        case Mode::Tween: {
            if (t >= duration_) {
                value_ = target_;
                return true;
            }
            value_ = from_ + (target_ - from_) * ease(curve_, t / duration_);
            return false;
        }
        case Mode::Spring: {
            // Closed-form damped oscillator about the target, evaluated from the
            // start so the result does not depend on the frame times.
            float s = t / 1000.0f;
            float w = 6.2831853f / spring_.response;
            float z = spring_.damping;
            float x0 = from_ - target_;
            float x, v;
            if (z < 0.999f) {
                float wd = w * std::sqrt(1 - z * z);
                float b = (v0_ + z * w * x0) / wd;
                float e = std::exp(-z * w * s), co = std::cos(wd * s), si = std::sin(wd * s);
                x = e * (x0 * co + b * si);
                v = e * (-z * w * (x0 * co + b * si) + wd * (b * co - x0 * si));
            } else if (z < 1.001f) {
                float b = v0_ + w * x0;
                float e = std::exp(-w * s);
                x = e * (x0 + b * s);
                v = e * (v0_ - w * b * s);
            } else {
                float root = w * std::sqrt(z * z - 1);
                float r1 = -z * w + root, r2 = -z * w - root;
                float c2 = (v0_ - r1 * x0) / (r2 - r1);
                float c1 = x0 - c2;
                float e1 = std::exp(r1 * s), e2 = std::exp(r2 * s);
                x = c1 * e1 + c2 * e2;
                v = c1 * r1 * e1 + c2 * r2 * e2;
            }
            // At rest when both the distance and the distance about to be covered
            // are below the tolerance.
            if (std::fabs(x) < spring_.restDelta && std::fabs(v) < spring_.restDelta * 20) {
                value_ = target_;
                return true;
            }
            value_ = target_ + x;
            velocity_ = v;
            return false;
        }
        case Mode::Decay: {
            float d = std::pow(decayPerMs_, t);
            value_ = from_ + (v0_ / 1000.0f) * (1 - d) / -std::log(decayPerMs_);
            velocity_ = v0_ * d;
            return std::fabs(velocity_) < kDecayRestSpeed;
        }
    }
    return false;
}

struct AnimatorAccess {
    static void step(size_t slot, uint32_t nowMs) {
        auto& list = liveList();
        Animated* a = list[slot];
        if (a->mode_ == Animated::Mode::Idle) return;
        float before = a->value_;
        bool finished = a->advance(nowMs);
        if (finished) {
            a->mode_ = Animated::Mode::Idle;
            a->velocity_ = 0;
        }
        // Either callback may retarget or destroy the animation, which the slot
        // then shows; nothing below may assume `a` is still what it was.
        if (a->value_ != before && a->onUpdate) {
            auto update = a->onUpdate;
            update(a->value_);
        }
        if (!finished || list[slot] != a || a->mode_ != Animated::Mode::Idle) return;
        if (a->onFinish) {
            auto finish = a->onFinish;
            finish();
        }
    }

    static int32_t overdue(const Deadline& d, uint32_t nowMs) { return overdueMs(d.dueMs_, nowMs); }

    // By index and up to the live size, as for animations: onDue may set
    // Deadlines (its own included) or destroy them.
    static void runDeadlines(uint32_t nowMs) {
        auto& list = deadlineList();
        for (size_t i = 0; i < list.size(); ++i) {
            Deadline* d = list[i];
            if (d == nullptr || !d->pending_ || overdueMs(d->dueMs_, nowMs) < 0) continue;
            d->pending_ = false;
            if (auto due = d->onDue) due();
        }
        for (Deadline*& d : list) {
            if (d != nullptr && !d->pending_) {
                d->registered_ = false;
                d = nullptr;
            }
        }
        list.erase(std::remove(list.begin(), list.end(), nullptr), list.end());
    }

    static void compact() {
        auto& list = liveList();
        for (Animated*& a : list) {
            if (a != nullptr && a->mode_ == Animated::Mode::Idle) {
                a->registered_ = false;
                a = nullptr;
            }
        }
        list.erase(std::remove(list.begin(), list.end(), nullptr), list.end());
    }
};

void PressHighlight::press() {
    down_ = true;
    hold_.stop();
    invalidateScreen();
}

void PressHighlight::release() {
    if (!down_) return;
    down_ = false;
    hold_.set(0);
    hold_.animateTo(1, Curve::Linear, motion::kPressReleaseMs);
}

void PressHighlight::cancel() {
    down_ = false;
    hold_.stop();
    invalidateScreen();
}

Deadline::~Deadline() {
    if (!registered_) return;
    auto& list = deadlineList();
    auto it = std::find(list.begin(), list.end(), this);
    if (it != list.end()) *it = nullptr;
}

void Deadline::at(uint32_t dueMs) {
    dueMs_ = dueMs;
    pending_ = true;
    if (!registered_) {
        registered_ = true;
        deadlineList().push_back(this);
    }
}

namespace animator {

bool step(uint32_t nowMs) {
    auto& list = liveList();
    bool any = false;
    // By index and up to the live size: callbacks may append new animations.
    for (size_t i = 0; i < list.size(); ++i) {
        if (list[i] == nullptr) continue;
        any = any || list[i]->running();
        AnimatorAccess::step(i, nowMs);
    }
    AnimatorAccess::compact();
    if (any) invalidateScreen();
    AnimatorAccess::runDeadlines(nowMs);
    return any;
}

bool active() {
    for (const Animated* a : liveList()) {
        if (a != nullptr && a->running()) return true;
    }
    return false;
}

bool scheduled() {
    for (const Deadline* d : deadlineList()) {
        if (d != nullptr && d->pending()) return true;
    }
    return false;
}

uint32_t untilDueMs(uint32_t nowMs) {
    uint32_t wait = UINT32_MAX;
    for (const Deadline* d : deadlineList()) {
        if (d == nullptr || !d->pending()) continue;
        int32_t overdue = AnimatorAccess::overdue(*d, nowMs);
        wait = std::min(wait, overdue >= 0 ? 0u : static_cast<uint32_t>(-overdue));
    }
    return wait;
}

}  // namespace animator

}  // namespace ui
