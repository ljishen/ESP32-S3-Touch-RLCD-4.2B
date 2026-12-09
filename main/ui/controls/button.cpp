#include "ui/controls/button.h"

#include "ui/controls/control_metrics.h"
#include "ui/controls/draw_util.h"

namespace ui {

namespace {

// The container of a control: solid ink normally, dotted when disabled. Text is
// never dimmed (grey is a texture, not a colour for type).
gfx::Paint outlinePaint(bool enabled) {
    return enabled ? gfx::kInk : gfx::Paint::tone(metrics::kDisabledTone);
}

}  // namespace

Button::Button(std::string title, Style style) : title(std::move(title)), style(style) {
    frame.h = metrics::kButtonHeight;
}

int Button::preferredWidth() const {
    int content = gfx::type::headline.width(title);
    if (icon != nullptr) content += icon->width + (title.empty() ? 0 : metrics::kButtonIconGap);
    return content + 2 * metrics::kButtonPadding;
}

void Button::draw(gfx::Canvas& c) {
    core::Rect r = bounds();
    int radius = r.h / 2;
    // A disabled filled button loses its fill and keeps a dotted outline, so the
    // title stays solid ink on paper.
    bool filled = style == Style::Filled && enabled;
    if (filled) {
        c.fillRoundRect(r, radius, gfx::kInk);
    } else if (style != Style::Plain) {
        c.strokeRoundRect(r, radius, outlinePaint(enabled));
    }

    const gfx::Font& font = gfx::type::headline;
    gfx::Paint ink = filled ? gfx::kPaper : gfx::kInk;
    int iconW = icon != nullptr ? icon->width + (title.empty() ? 0 : metrics::kButtonIconGap) : 0;
    int room = r.w - 2 * (style == Style::Plain ? 0 : metrics::kButtonPadding) - iconW;
    std::string shown = draw::ellipsize(title, font, room);
    int x = (r.w - iconW - font.width(shown)) / 2;
    if (icon != nullptr) {
        c.drawBitmap(*icon, x, (r.h - icon->height) / 2, ink);
        x += iconW;
    }
    c.drawText(shown, x, draw::opticalTop(font, shown, 0, r.h), font, ink);

    if (!pressed()) return;
    // Pressed swaps ink and paper inside the outline: a filled button turns
    // outlined, an outlined one filled. Plain text gets an ink capsule behind it.
    if (style == Style::Plain) {
        c.fillRoundRect(r, radius, gfx::Paint::invert());
    } else {
        c.fillRoundRect(r.inset(1), metrics::innerRadius(radius, 1), gfx::Paint::invert());
    }
}

IconButton::IconButton(const gfx::Bitmap* icon, int diameter, bool filled)
    : icon(icon), filled(filled) {
    frame.w = frame.h = diameter;
}

void IconButton::draw(gfx::Canvas& c) {
    int d = std::min(frame.w, frame.h);
    core::Rect r{(frame.w - d) / 2, (frame.h - d) / 2, d, d};
    bool solid = filled && enabled;
    if (solid) {
        c.fillRoundRect(r, d / 2, gfx::kInk);
    } else {
        c.strokeRoundRect(r, d / 2, outlinePaint(enabled));
    }
    gfx::Paint ink = solid ? gfx::kPaper : gfx::kInk;
    if (icon != nullptr) {
        draw::bitmapCentered(c, *icon, r, ink);
    } else {
        draw::text(c, r, text, *font, gfx::Align::Center, ink);
    }
    if (pressed()) c.fillRoundRect(r.inset(1), d / 2 - 1, gfx::Paint::invert());
}

}  // namespace ui
