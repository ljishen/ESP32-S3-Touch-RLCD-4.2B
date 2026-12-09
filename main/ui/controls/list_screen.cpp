#include "ui/controls/list_screen.h"

namespace ui {

ListScreen::ListScreen(std::string title, bool largeTitle) {
    this->title = std::move(title);
    this->largeTitle = largeTitle;
    add(&scroll_);
    list_.attach(scroll_);
    list_.builder = [this](ListBuilder& b) { build(b); };
}

void ListScreen::layout() {
    scroll_.frame = contentRect();
    // Also reports the offset to the navigation bar, which collapses the large title.
    setNavScroll(&scroll_);
}

}  // namespace ui
