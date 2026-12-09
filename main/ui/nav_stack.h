// NavStack: a stack of Screens with a navigation bar, slide transitions and the
// interactive back swipe. It owns the screens pushed onto it.
#pragma once

#include <memory>
#include <vector>

#include "ui/animation.h"
#include "ui/metrics.h"
#include "ui/screen.h"
#include "ui/view.h"

namespace ui {

class NavStack : public View {
public:
    NavStack();
    explicit NavStack(std::unique_ptr<Screen> root);
    ~NavStack() override;

    // Space kept free of bars and content: the status bar above, the home
    // indicator below. Screens see them through Screen::contentRect().
    void setInsets(int top, int bottom);

    // A new transition finishes any transition still running at once: interaction
    // never waits for animation.
    Screen* push(std::unique_ptr<Screen> screen, bool animated = true);
    template <typename T>
    T* push(std::unique_ptr<T> screen, bool animated = true) {
        T* raw = screen.get();
        push(std::unique_ptr<Screen>(std::move(screen)), animated);
        return raw;
    }
    // No-ops at the root. A popped screen is destroyed after its transition, never
    // inside the call, so a screen may pop itself from a callback.
    void pop(bool animated = true);
    void popToRoot(bool animated = true);
    // Back button behaviour: asks the top screen's onBack(), then pops. Returns
    // false when there was nothing to go back to (the shell then leaves the app).
    bool back();

    size_t depth() const { return screens_.size(); }
    Screen* top() const { return screens_.empty() ? nullptr : screens_.back().get(); }
    Screen* rootScreen() const { return screens_.empty() ? nullptr : screens_.front().get(); }
    bool transitioning() const { return from_ != nullptr; }

    // Interactive back, driven by the shell's left-edge pan. begin returns false if
    // there is nothing to go back to or the screen declines; then do not call the others.
    bool beginBackSwipe();
    void updateBackSwipe(int dx);         // finger travel from the start, px
    void endBackSwipe(float velocityX);   // px/s; settles to done or cancelled
    void cancelBackSwipe();

    void layout() override;
    void tick(uint32_t nowMs) override;
    void drawOverlay(gfx::Canvas& c) override;
    View* hitTest(core::Point local) override;
    bool wantsTouch() const override { return true; }
    void touch(const TouchEvent& e) override;

private:
    enum class Kind : uint8_t { None, Push, Pop };

    std::vector<std::unique_ptr<Screen>> screens_;
    std::unique_ptr<Screen> leaving_;             // popped, still sliding out
    std::vector<std::unique_ptr<Screen>> trash_;  // popped, destroyed on the next tick
    Screen* from_ = nullptr;   // outgoing screen during a transition
    Screen* to_ = nullptr;     // incoming screen
    Kind kind_ = Kind::None;
    Animated progress_;        // 0 = start of the transition, 1 = done
    bool swiping_ = false;     // the finger is scrubbing a pop
    bool reverting_ = false;   // the pop in progress ends by restoring the screen
    int insetTop_ = metrics::kStatusBarHeight;
    int insetBottom_ = 0;
    int pressed_ = -1;         // bar button being tracked: 0 = back, 1.. = right items
    const Screen* pressedOn_ = nullptr;  // whose bar it is; compared, never dereferenced
    PressHighlight press_;
    int lit_ = -1;             // button the highlight is on; outlives pressed_ by the release time

    void adopt(Screen* s);
    void startTransition(Kind kind, Screen* from, Screen* to, bool animated);
    void finishTransition();
    void placeScreens();
    void syncBarTitle(Screen& s, bool animated);
    void drawChrome(gfx::Canvas& c, Screen& s, core::Rect visible);
    bool hasBack(const Screen& s) const;
    core::Rect barRect() const;
    core::Rect backRect() const;
    core::Rect itemRect(const Screen& s, size_t index) const;
    int barButtonAt(const Screen& s, core::Point p) const;
    void fire(int button);
};

}  // namespace ui
