// Screen: the full-screen content of one navigation level. The NavStack that shows
// it draws the navigation bar from the configuration held here.
#pragma once

#include <functional>
#include <string>
#include <vector>

#include "gfx/canvas.h"
#include "ui/animation.h"
#include "ui/view.h"

namespace ui {

class NavStack;
class ListScreen;
class ScrollView;

// A button at the right of the navigation bar: an icon in a circular button, or
// plain text when `icon` is null.
struct BarItem {
    const gfx::Bitmap* icon = nullptr;
    std::string text;
    std::function<void()> action;
    bool enabled = true;
};

class Screen : public View {
public:
    // Navigation bar configuration. Call invalidate() after changing it while shown.
    std::string title;
    bool largeTitle = false;       // title starts large in the content and collapses into the bar
    bool showsBackButton = true;   // only drawn when there is a screen to go back to
    bool navBarHidden = false;     // the screen draws under the status bar itself
    std::vector<BarItem> rightItems;

    // The stack that shows this screen, or null.
    NavStack* nav() const { return nav_; }

    // Called when the screen becomes the visible one (pushed, or uncovered by a
    // pop) and when it stops being so (covered or popped). Start and stop work here.
    virtual void onAppear() {}
    virtual void onDisappear() {}
    // Back button, edge swipe and NavStack::back() ask first: return true to keep
    // the screen (after handling the request yourself, e.g. closing a search field).
    virtual bool onBack() { return false; }
    // The list this screen shows: itself if it is a ListScreen, a TabScreen's
    // selected tab's. Lets the debug console find rows without RTTI.
    virtual ListScreen* listScreen() { return nullptr; }

    // The area below the status and navigation bars and above the bottom inset, in
    // this screen's coordinates. Equals bounds() when the screen is not in a stack.
    core::Rect contentRect() const;
    // Height to leave free at the top of the scroll content for the large title
    // (0 when largeTitle is off).
    int largeTitleInset() const;

    // The bar follows this vertical scroll view: the large title moves with its
    // content and the bar title and hairline appear once content passes under the
    // bar. Sets the scroll view's leading content inset to largeTitleInset(). The
    // scroll view must be a descendant placed at the top of contentRect().
    void setNavScroll(ScrollView* scroll);
    // For screens that scroll some other way: content offset in pixels, 0 at rest.
    void setScrollOffset(int offsetY);
    int scrollOffset() const;

    // Paper background. Subclasses that draw call Screen::draw first.
    void draw(gfx::Canvas& c) override;

private:
    friend class NavStack;
    NavStack* nav_ = nullptr;
    ScrollView* navScroll_ = nullptr;
    int scrollOffset_ = 0;
    int insetTop_ = 0;     // status bar, set by the stack
    int insetBottom_ = 0;
    Animated barTitle_;    // 0 = large title showing, 1 = title in the bar
    bool barTitleWanted_ = false;
};

}  // namespace ui
