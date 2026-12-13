// ScrollView: content larger than the view, moved along one axis by the finger.
// 1:1 tracking, momentum, rubber band past the ends with a spring back, optional
// paging and pull-to-refresh, and a thin indicator that fades when movement stops.
#pragma once

#include <functional>

#include "ui/animation.h"
#include "ui/view.h"

namespace ui {

class ScrollView : public View {
public:
    enum class Axis : uint8_t { Vertical, Horizontal };

    explicit ScrollView(Axis axis = Axis::Vertical);

    // The scrolled container: add children to it, in content coordinates. Its size
    // is the content size along the axis and the view's size across it.
    View& content() { return content_; }
    // Length of the content along the axis, excluding insets.
    void setContentLength(int length);
    int contentLength() const { return length_; }
    // Extra scrollable space before and after the content (large title, tab bar,
    // home indicator). Content at rest starts `leading` pixels into the view.
    void setContentInsets(int leading, int trailing);
    int leadingInset() const { return insetLead_; }

    // Scroll position along the axis: 0 at rest at the start, negative while
    // pulled beyond it.
    int offset() const;
    int maxOffset() const;  // offset at the far end (0 if the content fits)
    // Clamped to the ends. Animated uses the standard scroll spring.
    void scrollTo(int offset, bool animated = false);
    // Scrolls the least distance that makes [start, start+length) of the content visible.
    void reveal(int start, int length, bool animated = true);

    bool bounces = true;         // rubber band beyond the ends
    bool alwaysBounces = false;  // bounce even when the content fits (pull to refresh, lists)
    bool showsIndicator = true;
    // Rest only at multiples of the view's length; a flick advances one page.
    bool paging = false;
    int page() const;
    int pageCount() const;
    void setPage(int page, bool animated = true);

    // Called whenever the offset changes, with the new offset along the axis.
    std::function<void(int)> onScroll;
    // Called when a paged view comes to rest on a different page.
    std::function<void(int)> onPageChanged;
    // Pull-to-refresh (vertical only): when set, pulling down beyond
    // metrics::kRefreshThreshold and releasing calls it; the spinner stays until
    // endRefreshing().
    std::function<void()> onRefresh;
    void endRefreshing();
    bool refreshing() const { return refreshing_; }

    bool dragging() const { return dragging_; }
    bool decelerating() const { return pos_.running(); }

    void layout() override;
    void drawOverlay(gfx::Canvas& c) override;
    bool wantsTouch() const override { return true; }
    bool shouldSteal(const TouchEvent& e) override;
    bool locksTouch() const override { return dragging_; }
    void touch(const TouchEvent& e) override;

private:
    Axis axis_;
    View content_;
    int length_ = 0;
    int insetLead_ = 0;
    int insetTrail_ = 0;
    Animated pos_;         // displayed offset along the axis
    Animated indicator_;   // 1 = shown, fades to 0
    Animated spin_;        // refresh spinner phase 0..1
    float dragRaw_ = 0;    // where 1:1 tracking would put the offset, unbounded
    int lastTouch_ = 0;    // finger position along the axis at the previous event
    int restPage_ = 0;
    int dragPage_ = 0;     // paging: the page the drag started from (or was heading for)
    bool dragging_ = false;
    bool caught_ = false;  // paging: the drag caught the pages moving
    float catchAt_ = 0;    // paging: the offset the drag began at
    bool refreshing_ = false;
    bool coasting_ = false;  // pos_ is in free decay and must be caught at the ends

    int viewLength() const;
    int along(core::Point p) const { return axis_ == Axis::Vertical ? p.y : p.x; }
    float minRest() const;  // rest offset at the start (negative while refreshing)
    float banded(float raw) const;
    void applyOffset();
    void beginDrag(const TouchEvent& e);
    void endDrag(float velocity);
    void settle();
    void showIndicator();
};

}  // namespace ui
