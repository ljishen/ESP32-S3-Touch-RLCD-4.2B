// System edge gestures, recognised from raw touch samples before the views see
// them. Pure logic: the shell supplies what each gesture does.
#pragma once

#include <cstdint>
#include <functional>

#include "core/geom.h"
#include "hal/hal.h"
#include "ui/touch_dispatch.h"

namespace sys::shell {

// Where a contact began: the bottom strip (Home), the left strip (Back) or the
// right part of the status bar (Control Center).
enum class Edge : uint8_t { None, Bottom, Left, TopRight };

struct EdgePan {
    enum class Phase : uint8_t { Begin, Move, End };
    Edge edge;
    Phase phase;
    core::Point pos;
    core::Point start;  // where the finger went down
    float vx;           // smoothed, px/s
    float vy;
    core::Point delta() const { return pos - start; }
};

// Width of the status bar's right part that pulls Control Center down.
inline constexpr int kTopRightZoneWidth = 140;
// Height of the bottom strip a home swipe may begin in. Taller than the
// 16 px of ui::metrics::kBottomGestureZone (where the home indicator sits): on
// the board the first sample of an everyday home swipe lies 4 to 53 px above
// the glass's edge (about 28 px typically), where the finger lands rather than
// later on its way up, so the 16 px strip caught about one swipe in three. A tap in the strip
// still reaches the views; only a pull upwards past the slop is the gesture.
inline constexpr int kBottomZoneHeight = 32;

class EdgeRecognizer {
public:
    // Asked once the finger has moved past the slop away from its edge: false
    // leaves the contact to the views.
    std::function<bool(Edge)> canBegin;
    std::function<void(const EdgePan&)> onPan;

    // Returns true when the sample belongs to a claimed gesture (the views must
    // not see it). Until a gesture is claimed the views see the contact too.
    bool feed(const hal::touch::Sample& sample);

    // The edge the current, still undecided contact began on.
    Edge candidate() const { return claimed_ ? Edge::None : candidate_; }
    core::Point start() const { return start_; }
    // Stops considering the current contact (it became something else: a long press).
    void abandon() { candidate_ = Edge::None; }
    // Ends a claimed gesture as if the finger had thrown it back; the views do not
    // get the rest of the contact.
    void cancel();

    static Edge edgeAt(core::Point p);

private:
    Edge candidate_ = Edge::None;
    core::Point start_;
    ui::VelocityTracker velocity_;
    bool contact_ = false;
    bool claimed_ = false;

    void emit(EdgePan::Phase phase, core::Point pos);
};

// Whether a released pan completes: it has covered more than `fraction` of
// `distance` or is still moving forwards faster than `flick` px/s, and is not
// being thrown back. `travelled` and `velocity` are positive in the gesture's direction.
bool panCompletes(float travelled, float velocity, float distance, float fraction = 0.3f,
                  float flick = 300.0f);

}  // namespace sys::shell
