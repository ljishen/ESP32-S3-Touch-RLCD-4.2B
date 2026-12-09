#include "ui/controls/empty_state.h"

#include "gfx/typography.h"
#include "ui/controls/control_metrics.h"
#include "ui/controls/draw_util.h"

namespace ui {

namespace {
namespace m = metrics;
constexpr int kButtonGap = 14;
}  // namespace

EmptyState::EmptyState(const gfx::Bitmap* icon, std::string title, std::string message)
    : icon(icon),
      title(std::move(title)),
      message(std::move(message)),
      button_("", Button::Style::Outlined) {
    button_.hidden = true;
    add(&button_);
}

void EmptyState::setAction(std::string label, std::function<void()> action) {
    button_.title = std::move(label);
    button_.onTap = std::move(action);
    button_.hidden = false;
    setNeedsLayout();
}

int EmptyState::textWidth() const {
    return frame.w - 2 * (m::kScreenMargin + m::kRowInset);
}

void EmptyState::layout() {
    messageHeight_ =
        message.empty() ? 0 : gfx::Canvas::measureTextBox(textWidth(), message, gfx::type::footnote, 3);
    int height = gfx::type::title.lineHeight;
    if (icon != nullptr) height += icon->height + m::kEmptyStateGap;
    if (!message.empty()) height += 2 + messageHeight_;
    if (!button_.hidden) height += kButtonGap + m::kButtonHeight;
    // The block is centred as a whole.
    top_ = (frame.h - height) / 2;
    int width = button_.preferredWidth();
    button_.frame = {(frame.w - width) / 2, top_ + height - m::kButtonHeight, width,
                     m::kButtonHeight};
}

void EmptyState::draw(gfx::Canvas& c) {
    int y = top_;
    int x = (frame.w - textWidth()) / 2;
    if (icon != nullptr) {
        c.drawBitmap(*icon, (frame.w - icon->width) / 2, y);
        y += icon->height + m::kEmptyStateGap;
    }
    const gfx::Font& font = gfx::type::title;
    draw::text(c, {x, y, textWidth(), font.lineHeight}, title, font, gfx::Align::Center);
    y += font.lineHeight + 2;
    if (!message.empty()) {
        c.drawTextBox({x, y, textWidth(), messageHeight_}, message, gfx::type::footnote,
                      gfx::Align::Center, gfx::kInk, 3, false);
    }
}

}  // namespace ui
