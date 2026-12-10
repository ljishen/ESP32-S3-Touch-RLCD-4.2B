#include "sys/shell/gestures.h"

#include <cmath>
#include <cstdlib>

#include "ui/metrics.h"
#include "ui/motion.h"

namespace sys::shell {

namespace m = ui::metrics;

namespace {
// The touch dispatcher's smoothing and lift rule (ui/touch_dispatch.cpp), so the
// shell and the views agree on what a flick is.
constexpr float kVelocityTauMs = 30.0f;
constexpr uint32_t kLiftGraceMs = 20;
}  // namespace

Edge EdgeRecognizer::edgeAt(core::Point p) {
    if (p.y >= m::kScreenHeight - m::kBottomGestureZone) return Edge::Bottom;
    if (p.y < m::kStatusBarHeight && p.x >= m::kScreenWidth - kTopRightZoneWidth) return Edge::TopRight;
    // The left strip before the rest of the bottom one; feed() turns a pull
    // upwards from that corner into Home.
    if (p.x < m::kEdgeGestureZone) return Edge::Left;
    if (p.y >= m::kScreenHeight - kBottomZoneHeight) return Edge::Bottom;
    return Edge::None;
}

void EdgeRecognizer::emit(EdgePan::Phase phase, core::Point pos) {
    if (onPan) onPan({candidate_, phase, pos, start_, vx_, vy_});
}

void EdgeRecognizer::track(core::Point p, uint32_t timeMs) {
    if (uint32_t dt = timeMs - lastMs_; dt > 0) {
        float blend = 1.0f - std::exp(-static_cast<float>(dt) / kVelocityTauMs);
        vx_ += blend * ((p.x - last_.x) * 1000.0f / dt - vx_);
        vy_ += blend * ((p.y - last_.y) * 1000.0f / dt - vy_);
        lastMs_ = timeMs;
    }
    last_ = p;
}

bool EdgeRecognizer::feed(const hal::touch::Sample& s) {
    core::Point p{s.x, s.y};
    if (!s.down) {
        bool wasClaimed = claimed_;
        if (claimed_) {
            // A finger that stopped before it lifted is not flicking, whether the
            // panel kept reporting the resting point or went quiet.
            if (p != last_) {
                track(p, s.timeMs);
            } else if (s.timeMs - lastMs_ > kLiftGraceMs) {
                float keep = std::exp(-static_cast<float>(s.timeMs - lastMs_ - kLiftGraceMs) / kVelocityTauMs);
                vx_ *= keep;
                vy_ *= keep;
            }
            emit(EdgePan::Phase::End, last_);
        }
        contact_ = claimed_ = false;
        candidate_ = Edge::None;
        return wasClaimed;
    }
    if (!contact_) {
        contact_ = true;
        candidate_ = edgeAt(p);
        start_ = last_ = p;
        lastMs_ = s.timeMs;
        vx_ = vy_ = 0;
        return false;
    }
    track(p, s.timeMs);
    if (claimed_) {
        emit(EdgePan::Phase::Move, p);
        return true;
    }
    if (candidate_ == Edge::None) return false;

    int dx = p.x - start_.x, dy = p.y - start_.y;
    // The lower-left corner lies in both strips: a pull upwards there is Home.
    if (candidate_ == Edge::Left && start_.y >= m::kScreenHeight - kBottomZoneHeight &&
        -dy > ui::motion::kTouchSlop && -dy > std::abs(dx)) {
        candidate_ = Edge::Bottom;
    }
    // Travel away from the edge, and across it.
    int along = candidate_ == Edge::Bottom ? -dy : candidate_ == Edge::Left ? dx : dy;
    int across = std::abs(candidate_ == Edge::Left ? dy : dx);
    if (across > ui::motion::kTouchSlop && across > along) {
        candidate_ = Edge::None;  // a scroll along the edge, not a pull from it
        return false;
    }
    if (along <= ui::motion::kTouchSlop) return false;
    if (canBegin && !canBegin(candidate_)) {
        candidate_ = Edge::None;
        return false;
    }
    claimed_ = true;
    emit(EdgePan::Phase::Begin, p);
    return true;
}

bool panCompletes(float travelled, float velocity, float distance, float fraction, float flick) {
    if (velocity <= -flick) return false;
    return velocity >= flick || travelled > distance * fraction;
}

}  // namespace sys::shell
