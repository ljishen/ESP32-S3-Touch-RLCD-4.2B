#include "ui/scroll_view.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "ui/metrics.h"
#include "ui/motion.h"
#include "ui/paging.h"

namespace ui {

namespace {

constexpr uint32_t kSpinPeriodMs = 900;

}  // namespace

ScrollView::ScrollView(Axis axis) : axis_(axis) {
    clips = true;
    add(&content_);
    pos_.onUpdate = [this](float) { applyOffset(); };
    pos_.onFinish = [this] { settle(); };
    // The spinner turns for as long as the refresh lasts.
    spin_.onFinish = [this] {
        if (!refreshing_) return;
        spin_.set(0);
        spin_.animateTo(1, Curve::Linear, kSpinPeriodMs);
    };
}

int ScrollView::viewLength() const {
    return axis_ == Axis::Vertical ? frame.h : frame.w;
}

void ScrollView::setContentLength(int length) {
    if (length == length_) return;
    length_ = length;
    setNeedsLayout();
}

void ScrollView::setContentInsets(int leading, int trailing) {
    if (leading == insetLead_ && trailing == insetTrail_) return;
    insetLead_ = leading;
    insetTrail_ = trailing;
    setNeedsLayout();
}

int ScrollView::offset() const {
    return static_cast<int>(std::lround(pos_.value()));
}

int ScrollView::maxOffset() const {
    return std::max(0, insetLead_ + length_ + insetTrail_ - viewLength());
}

float ScrollView::minRest() const {
    return refreshing_ ? -static_cast<float>(metrics::kRefreshThreshold) : 0.0f;
}

int ScrollView::pageCount() const {
    int view = std::max(1, viewLength());
    return std::max(1, (insetLead_ + length_ + insetTrail_ + view - 1) / view);
}

int ScrollView::page() const {
    int view = std::max(1, viewLength());
    return std::clamp((offset() + view / 2) / view, 0, pageCount() - 1);
}

void ScrollView::setPage(int page, bool animated) {
    restPage_ = std::clamp(page, 0, pageCount() - 1);
    scrollTo(restPage_ * viewLength(), animated);
}

void ScrollView::scrollTo(int offset, bool animated) {
    float target = static_cast<float>(std::clamp(offset, 0, maxOffset()));
    coasting_ = false;
    if (animated) {
        showIndicator();
        pos_.springTo(target, motion::kScrollSpring, 0);
    } else {
        pos_.set(target);
    }
}

void ScrollView::reveal(int start, int length, bool animated) {
    int top = offset() - insetLead_;  // content coordinate at the view's start
    int visible = viewLength() - insetLead_ - insetTrail_;
    if (start < top) {
        scrollTo(start, animated);
    } else if (start + length > top + visible) {
        scrollTo(start + length - visible, animated);
    }
}

void ScrollView::endRefreshing() {
    if (!refreshing_) return;
    refreshing_ = false;
    spin_.stop();
    if (!dragging_ && pos_.value() < 0) pos_.springTo(0, motion::kScrollSpring, 0);
    invalidate();
}

void ScrollView::layout() {
    // A shorter content or a taller view can leave the offset past the end.
    if (!dragging_ && !pos_.running()) {
        pos_.set(std::clamp(pos_.value(), minRest(), static_cast<float>(maxOffset())));
    }
    applyOffset();
}

void ScrollView::applyOffset() {
    int shown = insetLead_ - offset();
    core::Rect before = content_.frame;
    content_.frame = axis_ == Axis::Vertical ? core::Rect{0, shown, frame.w, length_}
                                             : core::Rect{shown, 0, length_, frame.h};
    if (content_.frame.origin() == before.origin()) return;
    invalidate();
    if (onScroll) onScroll(offset());
    // During free coasting the content must not run past its ends: hand over to
    // the spring, which keeps the speed and so overshoots a little and returns.
    if (!coasting_) return;
    float lo = minRest(), hi = static_cast<float>(maxOffset());
    float v = pos_.value();
    if (v >= lo && v <= hi) return;
    coasting_ = false;
    if (bounces) {
        pos_.springTo(v < lo ? lo : hi, motion::kScrollSpring, pos_.velocity());
    } else {
        pos_.set(v < lo ? lo : hi);
        settle();
    }
}

// Finger travel beyond an end moves the content less and less: the iOS curve,
// which approaches the view's length as the finger goes to infinity.
float ScrollView::banded(float raw) const {
    float lo = minRest(), hi = static_cast<float>(maxOffset());
    if (raw >= lo && raw <= hi) return raw;
    float bound = raw < lo ? lo : hi;
    if (!bounces) return bound;
    return bound + paging::rubberBand(raw - bound, static_cast<float>(std::max(1, viewLength())));
}

void ScrollView::beginDrag(const TouchEvent& e) {
    dragging_ = true;
    coasting_ = false;
    if (paging) {
        // Where the pages rest or are heading, and where they were caught: endDrag
        // turns from them.
        int view = std::max(1, viewLength());
        caught_ = pos_.running();
        catchAt_ = pos_.value();
        float heading = caught_ ? pos_.target() : pos_.value();
        dragPage_ = std::clamp(static_cast<int>(std::lround(heading / view)), 0, pageCount() - 1);
    }
    pos_.stop();
    // Invert banded() so that picking up an overscrolled view does not jump.
    float lo = minRest(), hi = static_cast<float>(maxOffset());
    float v = pos_.value();
    dragRaw_ = v;
    if (v < lo || v > hi) {
        float bound = v < lo ? lo : hi;
        dragRaw_ = bound + paging::unRubberBand(v - bound, static_cast<float>(std::max(1, viewLength())));
    }
    lastTouch_ = along(e.pos);
    showIndicator();
}

void ScrollView::endDrag(float velocity) {
    dragging_ = false;
    float lo = minRest(), hi = static_cast<float>(maxOffset());
    float v = pos_.value();

    if (onRefresh && !refreshing_ && axis_ == Axis::Vertical &&
        v <= -static_cast<float>(metrics::kRefreshThreshold)) {
        refreshing_ = true;
        lo = minRest();
        spin_.set(0);
        spin_.animateTo(1, Curve::Linear, kSpinPeriodMs);
        pos_.springTo(lo, motion::kScrollSpring, 0);
        auto refresh = onRefresh;  // the callback may replace itself
        refresh();
        return;
    }
    if (paging) {
        int view = std::max(1, viewLength());
        float at = v / static_cast<float>(view);  // in pages
        // Pages caught two pages on can be far from where they head, so a slow
        // release settles on the nearest page, not half a page from the heading.
        int target = static_cast<int>(std::lround(at));
        float heading = static_cast<float>(dragPage_ * view) - catchAt_;
        bool dragBack = caught_ && heading * (v - catchAt_) < 0;
        if (std::fabs(velocity) > paging::kFlick && dragBack) {
            // Caught and dragged against their heading: the next page past the finger.
            target = velocity > 0 ? static_cast<int>(std::floor(at)) + 1 : static_cast<int>(std::ceil(at)) - 1;
        } else if (std::fabs(velocity) > paging::kFlick) {
            // From the page they rest on or head to: a second quick flick turns a second page.
            target = dragPage_ + paging::step(v - static_cast<float>(dragPage_ * view), velocity,
                                              static_cast<float>(view), caught_);
        }
        target = std::clamp(target, 0, pageCount() - 1);
        pos_.springTo(static_cast<float>(std::min(target * view, maxOffset())),
                      motion::kScrollSpring, velocity);
        return;
    }
    if (v < lo || v > hi) {
        pos_.springTo(v < lo ? lo : hi, motion::kScrollSpring, 0);
    } else if (std::fabs(velocity) > motion::kScrollMinFlick) {
        coasting_ = true;
        pos_.decay(velocity, motion::kScrollDecayPerMs);
    } else {
        settle();
    }
}

void ScrollView::settle() {
    coasting_ = false;
    if (paging && page() != restPage_) {
        restPage_ = page();
        if (onPageChanged) onPageChanged(restPage_);
    }
    indicator_.set(1);
    indicator_.animateTo(0, Curve::Linear, motion::kIndicatorHoldMs + motion::kIndicatorFadeMs);
}

void ScrollView::showIndicator() {
    indicator_.set(1);
    invalidate();
}

bool ScrollView::shouldSteal(const TouchEvent& e) {
    if (dragging_) return false;
    if (e.phase == TouchEvent::Phase::Down) {
        // A touch on moving content stops it and scrolls from there; it must not
        // also press the row that happens to be under the finger.
        if (!pos_.running()) return false;
        beginDrag(e);
        return true;
    }
    bool scrollable = maxOffset() > 0 || alwaysBounces || onRefresh || refreshing_;
    core::Point d = e.delta();
    int mine = std::abs(along(d));
    int cross = std::abs(axis_ == Axis::Vertical ? d.x : d.y);
    if (!scrollable || mine <= motion::kTouchSlop || mine < cross) return false;
    beginDrag(e);
    return true;
}

void ScrollView::touch(const TouchEvent& e) {
    switch (e.phase) {
        case TouchEvent::Phase::Down:
            if (!dragging_ && pos_.running()) beginDrag(e);
            break;
        case TouchEvent::Phase::Move: {
            // As the tracking view this is asked the same question an ancestor is.
            if (!dragging_ && !shouldSteal(e)) break;
            dragRaw_ -= static_cast<float>(along(e.pos) - lastTouch_);
            lastTouch_ = along(e.pos);
            pos_.set(banded(dragRaw_));
            break;
        }
        case TouchEvent::Phase::Up:
            // Content moves against the finger.
            if (dragging_) endDrag(axis_ == Axis::Vertical ? -e.vy : -e.vx);
            break;
        case TouchEvent::Phase::Cancel:
            if (dragging_) endDrag(0);
            break;
    }
}

void ScrollView::drawOverlay(gfx::Canvas& c) {
    // Pull-to-refresh: an arc that closes as the pull approaches the threshold,
    // then turns while refreshing. It sits in the gap the pull opens.
    int pull = -offset();
    if ((onRefresh || refreshing_) && axis_ == Axis::Vertical && pull > 8) {
        float cx = frame.w / 2.0f;
        float cy = std::max(pull / 2.0f, pull - metrics::kRefreshThreshold / 2.0f);
        float r = metrics::kRefreshSpinnerSize / 2.0f - 1;
        if (refreshing_) {
            c.arc(cx, cy, r, 2, spin_.value() * 360.0f, 270, gfx::kInk);
        } else {
            float done = std::min(1.0f, static_cast<float>(pull) / metrics::kRefreshThreshold);
            c.arc(cx, cy, r, 2, 0, 330 * done, gfx::kInk);
        }
    }

    int total = insetLead_ + length_ + insetTrail_;
    int view = viewLength();
    if (!showsIndicator || indicator_.value() <= 0 || total <= view || view <= 0) return;
    // The thumb shrinks while the content is pulled past an end, like the content
    // itself is being compressed.
    int track = view - 2 * metrics::kIndicatorInset;
    int over = std::max(0, std::max(-offset(), offset() - maxOffset()));
    int length = std::max(metrics::kIndicatorMinLength, track * view / total);
    length = std::max(metrics::kIndicatorThickness + 4, length - over);
    int travel = track - length;
    int at = metrics::kIndicatorInset +
             std::clamp(travel * offset() / std::max(1, maxOffset()), 0, travel);
    int t = metrics::kIndicatorThickness;
    core::Rect thumb = axis_ == Axis::Vertical
                           ? core::Rect{frame.w - metrics::kIndicatorInset - t, at, t, length}
                           : core::Rect{at, frame.h - metrics::kIndicatorInset - t, length, t};
    // A paper halo keeps the thumb visible over ink content. The last part of the
    // indicator's life is drawn in grey: the nearest thing to a fade in one bit.
    float fadeStart = static_cast<float>(motion::kIndicatorFadeMs) /
                      (motion::kIndicatorHoldMs + motion::kIndicatorFadeMs);
    c.fillRoundRect(thumb.inset(-1), t / 2 + 1, gfx::kPaper);
    c.fillRoundRect(thumb, t / 2, indicator_.value() > fadeStart ? gfx::kInk : gfx::Paint::tone(8));
}

}  // namespace ui
