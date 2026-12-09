#include "ui/screen.h"

#include "ui/metrics.h"
#include "ui/scroll_view.h"

namespace ui {

core::Rect Screen::contentRect() const {
    if (nav_ == nullptr) return bounds();
    int top = insetTop_ + (navBarHidden ? 0 : metrics::kNavBarHeight);
    return {0, top, frame.w, frame.h - top - insetBottom_};
}

int Screen::largeTitleInset() const {
    return largeTitle ? metrics::kLargeTitleHeight : 0;
}

void Screen::setNavScroll(ScrollView* scroll) {
    navScroll_ = scroll;
    if (scroll != nullptr) scroll->setContentInsets(largeTitleInset(), insetBottom_);
    invalidate();
}

void Screen::setScrollOffset(int offsetY) {
    if (offsetY == scrollOffset_) return;
    scrollOffset_ = offsetY;
    invalidate();
}

int Screen::scrollOffset() const {
    return navScroll_ != nullptr ? navScroll_->offset() : scrollOffset_;
}

void Screen::draw(gfx::Canvas& c) {
    c.fillRect(bounds(), gfx::kPaper);
}

}  // namespace ui
