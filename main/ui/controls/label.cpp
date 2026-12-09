#include "ui/controls/label.h"

#include "ui/controls/draw_util.h"

namespace ui {

Label::Label(std::string text, const gfx::Font& font, gfx::Align align)
    : font(&font), align(align), text_(std::move(text)) {}

void Label::setText(std::string text) {
    if (text == text_) return;
    text_ = std::move(text);
    invalidate();
}

void Label::draw(gfx::Canvas& c) {
    if (maxLines == 1) {
        draw::text(c, bounds(), text_, *font, align, paint);
    } else {
        c.drawTextBox(bounds(), text_, *font, align, paint, maxLines, false);
    }
}

}  // namespace ui
