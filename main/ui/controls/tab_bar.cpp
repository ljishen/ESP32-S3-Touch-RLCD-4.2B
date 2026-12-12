#include "ui/controls/tab_bar.h"

#include <algorithm>
#include <cmath>

#include "gfx/typography.h"
#include "ui/controls/draw_util.h"
#include "ui/motion.h"

namespace ui {

namespace {
namespace m = metrics;
}

void TabBar::setItems(std::vector<TabItem> items) {
    items_ = std::move(items);
    itemWidth_ = m::kTabItemWidth;
    for (const TabItem& item : items_) {
        itemWidth_ = std::max(itemWidth_, gfx::type::caption.width(item.label) + 2 * m::kTabLabelInset);
    }
    itemWidth_ = std::min(itemWidth_, m::kTabItemMaxWidth);
    invalidate();
}

core::Size TabBar::preferredSize() const {
    return {count() * itemWidth_ + 2 * m::kTabBarPadding, m::kTabBarHeight};
}

void TabBar::select(int index, bool animated) {
    if (index < 0 || index >= count()) return;
    selected_ = index;
    if (animated) {
        pos_.animateTo(static_cast<float>(index), motion::kSelectCurve, motion::kSelectMs);
    } else {
        pos_.set(static_cast<float>(index));
    }
    invalidate();
}

// Selects on the lift, not the touch-down: the bar sits in the strip a home
// swipe begins in, and the swipe, once the shell claims it, must find that
// nothing has happened yet (it cancels the touch).
void TabBar::touch(const TouchEvent& e) {
    if (count() == 0) return;
    switch (e.phase) {
        case TouchEvent::Phase::Down: pressed_ = true; return;
        case TouchEvent::Phase::Move:
            if (!bounds().inset(-m::kPressSlop).contains(e.pos)) pressed_ = false;
            return;
        case TouchEvent::Phase::Cancel: pressed_ = false; return;
        case TouchEvent::Phase::Up: break;
    }
    if (!pressed_) return;
    pressed_ = false;
    int index = std::clamp((e.pos.x - m::kTabBarPadding) / itemWidth_, 0, count() - 1);
    if (index == selected_) return;
    select(index, true);
    feedback(Feedback::Tap);
    if (auto selectedFn = onSelect) selectedFn(index);
}

void TabBar::draw(gfx::Canvas& c) {
    core::Rect r = bounds();
    int radius = r.h / 2;
    c.fillRoundRect(r, radius, gfx::kPaper);
    c.strokeRoundRect(r, radius, gfx::kInk);
    int pad = m::kTabBarPadding;
    for (int i = 0; i < count(); ++i) {
        int x = pad + i * itemWidth_;
        const TabItem& item = items_[i];
        if (item.icon != nullptr) {
            c.drawBitmap(*item.icon, x + (itemWidth_ - item.icon->width) / 2, 4);
        }
        draw::text(c, {x + 2, 24, itemWidth_ - 4, 11}, item.label, gfx::type::caption,
                   gfx::Align::Center);
    }
    if (count() == 0) return;
    // Inverted, so icon and label under the capsule turn to paper as it passes.
    int x = pad + static_cast<int>(std::lround(pos_.value() * itemWidth_));
    c.fillRoundRect({x, pad, itemWidth_, r.h - 2 * pad}, m::innerRadius(radius, pad),
                    gfx::Paint::invert());
}

TabScreen::TabScreen() {
    add(&bar_);
    bar_.onSelect = [this](int index) {
        select(index, true);
        if (auto selectedFn = onSelect) selectedFn(index);
    };
}

Screen* TabScreen::addTab(std::string label, const gfx::Bitmap* icon,
                          std::unique_ptr<Screen> screen) {
    Screen* raw = addOwned(std::move(screen));
    raw->hidden = !tabs_.empty();
    tabs_.push_back(raw);
    items_.push_back({icon, std::move(label)});
    bar_.setItems(items_);
    bringToFront(&bar_);
    if (tabs_.size() == 1) syncBar();
    setNeedsLayout();
    return raw;
}

Screen* TabScreen::selectedScreen() const {
    return tabs_.empty() ? nullptr : tabs_[current_];
}

ListScreen* TabScreen::listScreen() {
    Screen* tab = selectedScreen();
    return tab != nullptr ? tab->listScreen() : nullptr;
}

void TabScreen::select(int index, bool animated) {
    if (index < 0 || index >= static_cast<int>(tabs_.size())) return;
    Screen* before = selectedScreen();
    Screen* after = tabs_[index];
    if (bar_.selected() != index) bar_.select(index, animated);
    if (before == after) return;
    current_ = index;
    before->hidden = true;
    after->hidden = false;
    if (appeared_) {
        before->onDisappear();
        after->onAppear();
    }
    syncBar();
}

void TabScreen::syncBar() {
    Screen* s = selectedScreen();
    if (s == nullptr) return;
    title = s->title;
    largeTitle = s->largeTitle;
    rightItems = s->rightItems;
    setScrollOffset(s->scrollOffset());
    invalidate();
}

void TabScreen::onAppear() {
    appeared_ = true;
    if (Screen* s = selectedScreen()) s->onAppear();
    syncBar();
}

void TabScreen::onDisappear() {
    appeared_ = false;
    if (Screen* s = selectedScreen()) s->onDisappear();
}

bool TabScreen::onBack() {
    Screen* s = selectedScreen();
    return s != nullptr && s->onBack();
}

void TabScreen::layout() {
    for (Screen* s : tabs_) s->frame = contentRect();
    core::Size size = bar_.preferredSize();
    bar_.frame = {(frame.w - size.w) / 2, frame.h - m::kTabBarBottomInset - size.h, size.w, size.h};
}

void TabScreen::tick(uint32_t) {
    // The navigation bar collapses the large title by this screen's offset, which
    // is the selected tab's.
    if (Screen* s = selectedScreen()) setScrollOffset(s->scrollOffset());
}

}  // namespace ui
