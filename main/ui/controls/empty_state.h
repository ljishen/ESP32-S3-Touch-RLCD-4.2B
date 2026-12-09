// EmptyState: what a screen shows instead of content it does not have ("No SD
// card", "No network"): a large icon, a title, a message and perhaps one action.
#pragma once

#include <functional>
#include <string>

#include "ui/controls/button.h"
#include "ui/view.h"

namespace ui {

class EmptyState : public View {
public:
    EmptyState(const gfx::Bitmap* icon, std::string title, std::string message = {});

    const gfx::Bitmap* icon;
    std::string title;
    std::string message;
    // Adds (or relabels) the button under the message.
    void setAction(std::string label, std::function<void()> action);
    Button& button() { return button_; }

    void layout() override;
    void draw(gfx::Canvas& c) override;

private:
    Button button_;
    int top_ = 0;
    int messageHeight_ = 0;

    int textWidth() const;
};

}  // namespace ui
