// Label: static text in a text style. One line is centred optically in the frame
// and cut with an ellipsis; more lines wrap from the top.
#pragma once

#include <string>

#include "gfx/typography.h"
#include "ui/view.h"

namespace ui {

class Label : public View {
public:
    Label() = default;
    explicit Label(std::string text, const gfx::Font& font = gfx::type::body,
                   gfx::Align align = gfx::Align::Left);

    const gfx::Font* font = &gfx::type::body;
    gfx::Align align = gfx::Align::Left;
    int maxLines = 1;  // 0 = as many as fit
    gfx::Paint paint = gfx::kInk;

    const std::string& text() const { return text_; }
    void setText(std::string text);
    // Size the text needs when wrapped to maxWidth.
    core::Size preferredSize(int maxWidth) const;

    void draw(gfx::Canvas& c) override;

private:
    std::string text_;
};

}  // namespace ui
