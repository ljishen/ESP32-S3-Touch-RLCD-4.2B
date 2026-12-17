#include "ui/controls/search_field.h"

#include "gfx/icons.h"
#include "gfx/typography.h"
#include "ui/controls/control_metrics.h"
#include "ui/controls/draw_util.h"

namespace ui {

namespace m = metrics;

void SearchField::draw(gfx::Canvas& c) {
    core::Rect r = bounds();
    c.strokeRoundRect(r, m::kTextFieldRadius);
    const gfx::Bitmap& glyph = gfx::icon::search_16;
    c.drawBitmap(glyph, m::kTextFieldInset, (r.h - glyph.height) / 2);
    core::Rect area{m::kTextFieldInset + glyph.width + 8, 0, r.w - 2 * m::kTextFieldInset - glyph.width - 8, r.h};
    if (text.empty()) {
        // As in TextField: the placeholder is a size smaller rather than grey.
        draw::text(c, area, placeholder, gfx::type::footnote);
    } else {
        draw::text(c, area, text, gfx::type::body);
    }
    if (pressed()) c.fillRoundRect(r.inset(1), m::innerRadius(m::kTextFieldRadius, 1), gfx::Paint::invert());
}

}  // namespace ui
