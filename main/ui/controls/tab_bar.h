// TabBar: the floating capsule of tabs, and TabScreen: a screen that keeps one
// child screen per tab alive and shows the selected one.
#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "ui/animation.h"
#include "ui/controls/control_metrics.h"
#include "ui/screen.h"
#include "ui/view.h"

namespace ui {

struct TabItem {
    const gfx::Bitmap* icon;  // 20 px
    std::string label;
};

class TabBar : public View {
public:
    void setItems(std::vector<TabItem> items);
    int count() const { return static_cast<int>(items_.size()); }
    // Every item has the same width: metrics::kTabItemWidth, or what the longest
    // label needs if that is more (up to metrics::kTabItemMaxWidth).
    int itemWidth() const { return itemWidth_; }
    // The bar's natural size: the items side by side plus the capsule's padding.
    core::Size preferredSize() const;

    int selected() const { return selected_; }
    void select(int index, bool animated = false);  // does not call onSelect
    std::function<void(int)> onSelect;

    bool wantsTouch() const override { return true; }
    void touch(const TouchEvent& e) override;
    void draw(gfx::Canvas& c) override;

private:
    std::vector<TabItem> items_;
    int itemWidth_ = metrics::kTabItemWidth;
    int selected_ = 0;
    bool pressed_ = false;  // a touch began on the bar and has stayed near it
    Animated pos_;  // selection capsule position, in items
};

// The children are Screens, so each tab has its own title, large-title flag, bar
// items and scroll offset; TabScreen mirrors those of the selected tab into its
// own navigation bar. Switching does not animate the content, as on iOS.
// A tab's scrolling content must leave metrics::kTabBarClearance free at the
// bottom (ListScreen: list().setBottomPadding(metrics::kTabBarClearance)).
class TabScreen : public Screen {
public:
    TabScreen();

    Screen* addTab(std::string label, const gfx::Bitmap* icon, std::unique_ptr<Screen> screen);
    template <typename T>
    T* addTab(std::string label, const gfx::Bitmap* icon, std::unique_ptr<T> screen) {
        T* raw = screen.get();
        addTab(std::move(label), icon, std::unique_ptr<Screen>(std::move(screen)));
        return raw;
    }

    int selected() const { return current_; }
    void select(int index, bool animated = false);  // does not call onSelect
    Screen* selectedScreen() const;
    // Called when the user picks another tab, after the switch.
    std::function<void(int)> onSelect;
    TabBar& tabBar() { return bar_; }
    // Call after a tab changed its title or bar items while selected.
    void syncBar();

    void onAppear() override;
    void onDisappear() override;
    bool onBack() override;
    ListScreen* listScreen() override;
    void layout() override;
    void tick(uint32_t nowMs) override;

private:
    std::vector<Screen*> tabs_;  // owned as children
    std::vector<TabItem> items_;
    TabBar bar_;
    int current_ = 0;
    bool appeared_ = false;
};

}  // namespace ui
