// SearchField: looks like a text field with a magnifier, and is a button.
// Tapping it raises the keyboard over the whole screen (presentTextEntry),
// which leaves no room for results beside a field that edits in place.
#pragma once

#include <string>

#include "ui/controls/control.h"

namespace ui {

class SearchField : public Control {
public:
    std::string text;
    std::string placeholder;  // drawn while text is empty

    void draw(gfx::Canvas& c) override;
};

}  // namespace ui
