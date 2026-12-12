#include "ui/nav_stack.h"

#include <algorithm>
#include <cmath>

#include "gfx/icons.h"
#include "gfx/typography.h"
#include "ui/motion.h"

namespace ui {

namespace {

// The bar title takes over once the large title's baseline has gone under the bar.
constexpr int kCollapseOffset = 28;
constexpr uint32_t kBarTitleMs = 160;
constexpr int kBarTitleRise = 12;      // px the bar title travels as it appears
constexpr int kLargeTitleTop = 3;      // large title line box below the bar
constexpr int kTextItemPadding = 6;    // around a text bar item

}  // namespace

NavStack::NavStack() {
    clips = true;
    progress_.onUpdate = [this](float) { placeScreens(); };
    progress_.onFinish = [this] { finishTransition(); };
}

NavStack::NavStack(std::unique_ptr<Screen> root) : NavStack() {
    push(std::move(root), false);
}

NavStack::~NavStack() {
    // Screens are destroyed with this object; none of them should call back into it.
    for (auto& s : screens_) s->nav_ = nullptr;
    if (leaving_) leaving_->nav_ = nullptr;
}

void NavStack::setInsets(int top, int bottom) {
    insetTop_ = top;
    insetBottom_ = bottom;
    for (auto& s : screens_) {
        s->insetTop_ = top;
        s->insetBottom_ = bottom;
        s->setNeedsLayout();
    }
}

void NavStack::adopt(Screen* s) {
    s->nav_ = this;
    s->insetTop_ = insetTop_;
    s->insetBottom_ = insetBottom_;
    s->frame = bounds();
    s->hidden = false;
    add(s);
    syncBarTitle(*s, false);
}

Screen* NavStack::push(std::unique_ptr<Screen> screen, bool animated) {
    if (!screen) return nullptr;
    finishTransition();
    Screen* previous = top();
    Screen* s = screen.get();
    screens_.push_back(std::move(screen));
    adopt(s);
    if (previous != nullptr) previous->onDisappear();
    s->onAppear();
    if (previous != nullptr) startTransition(Kind::Push, previous, s, animated);
    return s;
}

void NavStack::pop(bool animated) {
    finishTransition();
    if (screens_.size() < 2) return;
    leaving_ = std::move(screens_.back());
    screens_.pop_back();
    Screen* to = top();
    to->hidden = false;
    leaving_->onDisappear();
    to->onAppear();
    startTransition(Kind::Pop, leaving_.get(), to, animated);
}

void NavStack::popToRoot(bool animated) {
    finishTransition();
    // The screens in between never show again; only the top one slides away.
    while (screens_.size() > 2) {
        std::unique_ptr<Screen> middle = std::move(screens_[screens_.size() - 2]);
        screens_.erase(screens_.end() - 2);
        middle->removeFromParent();
        trash_.push_back(std::move(middle));
    }
    pop(animated);
}

bool NavStack::back() {
    finishTransition();
    Screen* s = top();
    if (s == nullptr) return false;
    if (s->onBack()) return true;
    if (screens_.size() < 2) return false;
    pop();
    return true;
}

void NavStack::startTransition(Kind kind, Screen* from, Screen* to, bool animated) {
    kind_ = kind;
    from_ = from;
    to_ = to;
    reverting_ = false;
    progress_.set(0);
    if (animated) {
        progress_.animateTo(1, motion::kPushCurve, motion::kPushMs);
        placeScreens();
    } else {
        finishTransition();
    }
}

void NavStack::finishTransition() {
    if (from_ == nullptr) return;
    Screen* from = from_;
    Screen* to = to_;
    Kind kind = kind_;
    from_ = to_ = nullptr;
    kind_ = Kind::None;
    swiping_ = false;
    progress_.stop();
    if (kind == Kind::Push) {
        from->hidden = true;
    } else if (reverting_) {
        // The back swipe was abandoned: the screen that was leaving stays.
        to->hidden = true;
        to->onDisappear();
        screens_.push_back(std::move(leaving_));
        from->onAppear();
    } else {
        from->removeFromParent();
        trash_.push_back(std::move(leaving_));
    }
    reverting_ = false;
    placeScreens();
    invalidate();
}

bool NavStack::beginBackSwipe() {
    finishTransition();
    Screen* s = top();
    if (s == nullptr || screens_.size() < 2 || s->onBack()) return false;
    pop(true);
    // Same transition as a pop, but scrubbed by the finger instead of the clock,
    // and undone if the swipe ends without committing.
    progress_.set(0);
    swiping_ = true;
    reverting_ = true;
    return true;
}

void NavStack::updateBackSwipe(int dx) {
    if (!swiping_) return;
    progress_.set(std::clamp(static_cast<float>(dx) / std::max(1, frame.w), 0.0f, 1.0f));
}

void NavStack::endBackSwipe(float velocityX) {
    if (!swiping_) return;
    swiping_ = false;
    float p = progress_.value();
    bool commit = velocityX > motion::kBackSwipeFlick ||
                  (p > 0.5f && velocityX > -motion::kBackSwipeFlick);
    reverting_ = !commit;
    float remaining = commit ? 1 - p : p;
    auto ms = static_cast<uint32_t>(motion::kPushMs * remaining);
    ms = easeOutMs(remaining * frame.w, commit ? velocityX : -velocityX, motion::kSettleMinMs, ms);
    // Reversing means running the same transition back to its start.
    static_assert(motion::kPushCurve == Curve::EaseOut, "easeOutMs assumes it");
    progress_.animateTo(commit ? 1.0f : 0.0f, motion::kPushCurve, ms);
}

void NavStack::cancelBackSwipe() {
    if (swiping_) endBackSwipe(-2 * motion::kBackSwipeFlick);
}

void NavStack::placeScreens() {
    int w = frame.w;
    for (auto& s : screens_) s->frame = bounds();
    if (from_ == nullptr) return;
    float p = progress_.value();
    // The screen on top travels the full width; the one beneath a third of it.
    auto full = [w](float t) { return static_cast<int>(std::lround(w * t)); };
    auto third = [w](float t) { return static_cast<int>(std::lround(w * motion::kPushParallax * t)); };
    from_->frame = bounds();
    to_->frame = bounds();
    if (kind_ == Kind::Push) {
        to_->frame.x = full(1 - p);
        from_->frame.x = -third(p);
    } else {
        from_->frame.x = full(p);
        to_->frame.x = -third(1 - p);
    }
    invalidate();
}

void NavStack::layout() {
    placeScreens();
}

void NavStack::syncBarTitle(Screen& s, bool animated) {
    bool want = !s.largeTitle || s.scrollOffset() >= kCollapseOffset;
    if (animated && want == s.barTitleWanted_) return;
    s.barTitleWanted_ = want;
    if (animated) {
        s.barTitle_.animateTo(want ? 1.0f : 0.0f, Curve::EaseOut, kBarTitleMs);
    } else {
        s.barTitle_.set(want ? 1.0f : 0.0f);
    }
}

void NavStack::tick(uint32_t) {
    trash_.clear();
    if (from_ != nullptr) syncBarTitle(*from_, true);
    if (Screen* s = top()) syncBarTitle(*s, true);
}

bool NavStack::hasBack(const Screen& s) const {
    return s.showsBackButton && &s != rootScreen();
}

core::Rect NavStack::barRect() const {
    return {0, insetTop_, frame.w, metrics::kNavBarHeight};
}

core::Rect NavStack::backRect() const {
    int d = metrics::kNavButtonSize;
    return {metrics::kNavBackButtonX, insetTop_ + (metrics::kNavBarHeight - d) / 2, d, d};
}

// Right items are laid out from the trailing edge inwards, first item outermost.
core::Rect NavStack::itemRect(const Screen& s, size_t index) const {
    int d = metrics::kNavButtonSize;
    int right = frame.w - metrics::kNavBackButtonX;
    core::Rect r;
    for (size_t i = 0; i <= index && i < s.rightItems.size(); ++i) {
        const BarItem& item = s.rightItems[i];
        int w = item.icon != nullptr ? d : gfx::type::headline.width(item.text) + 2 * kTextItemPadding;
        r = {right - w, insetTop_ + (metrics::kNavBarHeight - d) / 2, w, d};
        right -= w + metrics::kNavItemGap;
    }
    return r;
}

int NavStack::barButtonAt(const Screen& s, core::Point p) const {
    if (s.navBarHidden) return -1;
    // Touch targets are the full bar height and at least 36 wide.
    auto target = [this](core::Rect r) {
        int grow = std::max(0, (metrics::kMinTouchTarget - r.w) / 2);
        return core::Rect{r.x - grow, barRect().y, r.w + 2 * grow, barRect().h};
    };
    p = p - s.frame.origin();
    if (hasBack(s) && target(backRect()).contains(p)) return 0;
    for (size_t i = 0; i < s.rightItems.size(); ++i) {
        if (s.rightItems[i].enabled && target(itemRect(s, i)).contains(p)) return static_cast<int>(i) + 1;
    }
    return -1;
}

View* NavStack::hitTest(core::Point local) {
    Screen* s = top();
    // While the finger scrubs a back swipe nothing else is touchable.
    if (hidden || !enabled || !bounds().contains(local) || s == nullptr || swiping_) return nullptr;
    if (barButtonAt(*s, local) >= 0) return this;
    // During a transition only the screen that is arriving takes touches.
    return s->hitTest(local - s->frame.origin());
}

void NavStack::touch(const TouchEvent& e) {
    Screen* s = top();
    switch (e.phase) {
        case TouchEvent::Phase::Down:
            pressed_ = s != nullptr ? barButtonAt(*s, e.pos) : -1;
            pressedOn_ = s;
            lit_ = pressed_;
            if (pressed_ >= 0) press_.press();
            break;
        case TouchEvent::Phase::Move:
            // Sliding off the button lets go of it, as on any button.
            if (pressed_ >= 0 && (s != pressedOn_ || barButtonAt(*s, e.pos) != pressed_)) {
                pressed_ = -1;
                press_.cancel();
            }
            break;
        case TouchEvent::Phase::Up:
            if (pressed_ >= 0 && s == pressedOn_) {
                int button = pressed_;
                pressed_ = -1;
                press_.release();
                fire(button);
            }
            break;
        case TouchEvent::Phase::Cancel:
            pressed_ = -1;
            press_.cancel();
            break;
    }
}

void NavStack::fire(int button) {
    if (button == 0) {
        back();
        return;
    }
    Screen* s = top();
    size_t index = static_cast<size_t>(button - 1);
    if (s == nullptr || index >= s->rightItems.size() || !s->rightItems[index].action) return;
    auto action = s->rightItems[index].action;  // the action may rebuild the items
    action();
}

void NavStack::drawChrome(gfx::Canvas& c, Screen& s, core::Rect visible) {
    if (visible.empty()) return;
    c.save();
    c.clip(visible);
    c.translate(s.frame.x, s.frame.y);
    core::Rect content = s.contentRect();

    if (s.largeTitle && !s.navBarHidden) {
        c.save();
        c.clip(content);
        int x = metrics::kLargeTitleX;
        c.drawTextBox({x, content.y + kLargeTitleTop - s.scrollOffset(), frame.w - 2 * x,
                       gfx::type::largeTitle.lineHeight},
                      s.title, gfx::type::largeTitle);
        c.restore();
    }

    if (!s.navBarHidden) {
        core::Rect bar = barRect();
        c.fillRect(bar, gfx::kPaper);
        int lit = press_.active() && pressedOn_ == &s ? lit_ : -1;

        int reserved = 0;  // widest side decides how much room a centred title has
        if (hasBack(s)) {
            core::Rect r = backRect();
            float cx = r.x + r.w / 2.0f, cy = r.y + r.h / 2.0f;
            bool on = lit == 0;
            if (on) {
                c.fillCircle(cx, cy, r.w / 2.0f, gfx::kInk);
            } else {
                c.strokeCircle(cx, cy, r.w / 2.0f, gfx::kInk, 1);
            }
            const gfx::Bitmap& icon = gfx::icon::chevron_left_16;
            c.drawBitmap(icon, r.x + (r.w - icon.width) / 2, r.y + (r.h - icon.height) / 2,
                         on ? gfx::kPaper : gfx::kInk);
            reserved = r.right();
        }
        for (size_t i = 0; i < s.rightItems.size(); ++i) {
            const BarItem& item = s.rightItems[i];
            core::Rect r = itemRect(s, i);
            bool on = lit == static_cast<int>(i) + 1;
            gfx::Paint fg = on ? gfx::kPaper : gfx::kInk;
            if (item.icon != nullptr) {
                float cx = r.x + r.w / 2.0f, cy = r.y + r.h / 2.0f;
                if (on) {
                    c.fillCircle(cx, cy, r.w / 2.0f, gfx::kInk);
                } else {
                    c.strokeCircle(cx, cy, r.w / 2.0f, gfx::kInk, 1);
                }
                c.drawBitmap(*item.icon, r.x + (r.w - item.icon->width) / 2,
                             r.y + (r.h - item.icon->height) / 2, fg);
            } else {
                if (on) c.fillRoundRect(r, r.h / 2, gfx::kInk);
                c.drawTextBox(r, item.text, gfx::type::headline, gfx::Align::Center, fg);
            }
            reserved = std::max(reserved, frame.w - r.x);
        }

        float shown = s.barTitle_.value();
        if (shown > 0) {
            int side = reserved + 8;
            c.save();
            c.clip(bar);
            int rise = static_cast<int>(std::lround((1 - shown) * kBarTitleRise));
            c.drawTextBox({side, bar.y + rise, frame.w - 2 * side, bar.h}, s.title,
                          gfx::type::headline, gfx::Align::Center);
            c.restore();
        }
        // A hairline marks the bar's edge only while content is scrolled under it.
        if (s.scrollOffset() > (s.largeTitle ? kCollapseOffset : 0)) {
            c.hline(0, bar.bottom() - 1, frame.w, gfx::Paint::tone(metrics::kHairlineTone));
        }
    }
    c.restore();
}

void NavStack::drawOverlay(gfx::Canvas& c) {
    if (from_ == nullptr) {
        if (Screen* s = top()) drawChrome(c, *s, bounds());
        return;
    }
    // The upper screen covers the lower one from its leading edge to the right;
    // each bar is drawn only where its own screen shows.
    Screen* upper = kind_ == Kind::Push ? to_ : from_;
    Screen* lower = kind_ == Kind::Push ? from_ : to_;
    int edge = std::clamp(upper->frame.x, 0, frame.w);
    drawChrome(c, *lower, {0, 0, edge, frame.h});
    drawChrome(c, *upper, {edge, 0, frame.w - edge, frame.h});
    // Without shading, a line is what separates the sliding screen from the one beneath.
    if (edge > 0) c.vline(edge - 1, 0, frame.h, gfx::kInk);
}

}  // namespace ui
