// ListScreen: a screen that is one scrolling ListView under a (large) title. Most
// settings-like screens subclass it and override build().
#pragma once

#include <string>

#include "ui/controls/list_view.h"
#include "ui/screen.h"
#include "ui/scroll_view.h"

namespace ui {

class ListScreen : public Screen {
public:
    explicit ListScreen(std::string title = {}, bool largeTitle = true);

    // Describe the list here (or assign list().builder instead).
    virtual void build(ListBuilder&) {}
    // Rebuild from build(), keeping the scroll position. Call it when the data
    // changes: typically from tick() when a service version moves.
    void reload() { list_.reload(); }

    ScrollView& scroll() { return scroll_; }
    ListView& list() { return list_; }

    ListScreen* listScreen() override { return this; }
    void onAppear() override { reload(); }
    void layout() override;

private:
    ScrollView scroll_;
    ListView list_;
};

}  // namespace ui
