#include "sys/shell/gestures.h"

#include <cstdlib>

#include "ui/metrics.h"
#include "ui/motion.h"

namespace sys::shell {

namespace m = ui::metrics;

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
    if (onPan) onPan({candidate_, phase, pos, start_, velocity_.vx(), velocity_.vy()});
}

void EdgeRecognizer::cancel() {
    constexpr float kThrownBack = 1000.0f;  // px/s, far past every flick
    if (claimed_) {
        claimed_ = false;  // first: onPan may come back here
        if (onPan) {
            onPan({candidate_, EdgePan::Phase::End, velocity_.last(), start_,
                   candidate_ == Edge::Left ? -kThrownBack : 0,
                   candidate_ == Edge::Bottom ? kThrownBack : candidate_ == Edge::TopRight ? -kThrownBack : 0});
        }
    }
    candidate_ = Edge::None;
}

bool EdgeRecognizer::feed(const hal::touch::Sample& s) {
    core::Point p{s.x, s.y};
    if (!s.down) {
        bool wasClaimed = claimed_;
        contact_ = claimed_ = false;
        if (wasClaimed) {
            velocity_.lift(p, s.timeMs);
            emit(EdgePan::Phase::End, p);
        }
        candidate_ = Edge::None;
        return wasClaimed;
    }
    if (!contact_) {
        contact_ = true;
        candidate_ = edgeAt(p);
        start_ = p;
        velocity_.start(p, s.timeMs);
        return false;
    }
    velocity_.add(p, s.timeMs);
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
