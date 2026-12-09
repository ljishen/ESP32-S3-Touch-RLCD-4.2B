#include "ui/controls/draw_util.h"

#include <cmath>

namespace ui::draw {

namespace {

// Decodes the character at `i` and advances past it. Malformed bytes decode as
// themselves so the walk always makes progress.
uint32_t nextChar(std::string_view s, size_t& i) {
    auto b = static_cast<uint8_t>(s[i]);
    int extra = b >= 0xF0 ? 3 : b >= 0xE0 ? 2 : b >= 0xC0 ? 1 : 0;
    uint32_t cp = extra == 0 ? b : b & (0x3F >> extra);
    ++i;
    for (; extra > 0 && i < s.size() && (static_cast<uint8_t>(s[i]) & 0xC0) == 0x80; --extra, ++i) {
        cp = (cp << 6) | (static_cast<uint8_t>(s[i]) & 0x3F);
    }
    return cp;
}

// CJK ideographs, kana and full-width forms: glyphs designed on an em square.
bool isEmSquare(uint32_t cp) {
    return cp >= 0x2E80;
}

}  // namespace

int opticalTop(const gfx::Font& font, std::string_view text, int top, int height) {
    for (size_t i = 0; i < text.size();) {
        uint32_t cp = nextChar(text, i);
        if (!isEmSquare(cp)) continue;
        if (const gfx::Glyph* g = font.glyph(cp)) {
            // Noto Sans SC's em square sits 0.88 em above the baseline.
            int em = g->advance;
            int emTop = font.ascent - static_cast<int>(std::lround(em * 0.88f));
            return top + (height - em) / 2 - emTop;
        }
    }
    const gfx::Glyph* cap = font.glyph('H');
    if (cap == nullptr) cap = font.glyph('0');  // numeral faces have no letters
    if (cap == nullptr) return top + (height - font.lineHeight) / 2;
    return top + (height - cap->height) / 2 - cap->yOffset;
}

std::string ellipsize(std::string_view text, const gfx::Font& font, int maxWidth) {
    if (font.width(text) <= maxWidth) return std::string(text);
    const char* dots = font.glyph(0x2026) != nullptr ? "\xE2\x80\xA6" : "...";
    int room = maxWidth - font.width(dots);
    size_t end = 0;
    for (size_t i = 0; i < text.size();) {
        nextChar(text, i);
        if (font.width(text.substr(0, i)) > room) break;
        end = i;
    }
    // Trailing spaces before the dots look like a gap in the word.
    while (end > 0 && text[end - 1] == ' ') --end;
    return std::string(text.substr(0, end)) + dots;
}

int text(gfx::Canvas& c, core::Rect box, std::string_view text, const gfx::Font& font,
         gfx::Align align, gfx::Paint paint) {
    std::string cut;
    int width = font.width(text);
    if (width > box.w) {
        cut = ellipsize(text, font, box.w);
        text = cut;
        width = font.width(text);
    }
    int x = box.x;
    if (align == gfx::Align::Center) x += (box.w - width) / 2;
    if (align == gfx::Align::Right) x = box.right() - width;
    c.drawText(text, x, opticalTop(font, text, box.y, box.h), font, paint);
    return width;
}

size_t lastCharLength(std::string_view text) {
    size_t n = 0;
    while (n < text.size()) {
        ++n;
        if ((static_cast<uint8_t>(text[text.size() - n]) & 0xC0) != 0x80) break;
    }
    return n;
}

size_t charCount(std::string_view text) {
    size_t count = 0;
    for (size_t i = 0; i < text.size(); ++count) nextChar(text, i);
    return count;
}

void bitmapCentered(gfx::Canvas& c, const gfx::Bitmap& bitmap, core::Rect box, gfx::Paint paint) {
    c.drawBitmap(bitmap, box.x + (box.w - bitmap.width) / 2, box.y + (box.h - bitmap.height) / 2,
                 paint);
}

void chevron(gfx::Canvas& c, int cx, int cy, int size, Direction direction, gfx::Paint paint) {
    // Two 2 px strokes meeting at a right angle; coordinates are pixel centres.
    float half = size / 2.0f - 1.0f;
    float depth = half / 2.0f;
    float x = cx + 0.5f, y = cy + 0.5f;
    bool horizontal = direction == Direction::Left || direction == Direction::Right;
    float sign = (direction == Direction::Right || direction == Direction::Down) ? 1.0f : -1.0f;
    if (horizontal) {
        float tip = x + sign * depth, back = x - sign * depth;
        c.line(back, y - half, tip, y, paint, 2.0f);
        c.line(tip, y, back, y + half, paint, 2.0f);
    } else {
        float tip = y + sign * depth, back = y - sign * depth;
        c.line(x - half, back, x, tip, paint, 2.0f);
        c.line(x, tip, x + half, back, paint, 2.0f);
    }
}

void checkmark(gfx::Canvas& c, core::Rect box, gfx::Paint paint) {
    float s = std::min(box.w, box.h) / 14.0f;
    float x = box.midX() - 7 * s, y = box.midY() - 7 * s;
    c.line(x + 2.0f * s, y + 7.5f * s, x + 5.5f * s, y + 11.0f * s, paint, 2.0f);
    c.line(x + 5.5f * s, y + 11.0f * s, x + 12.0f * s, y + 3.5f * s, paint, 2.0f);
}

void plus(gfx::Canvas& c, core::Rect box, gfx::Paint paint) {
    int size = std::min(box.w, box.h) & ~1;  // even, so the 2 px bars centre exactly
    int x = box.x + (box.w - size) / 2, y = box.y + (box.h - size) / 2;
    c.fillRect({x, y + size / 2 - 1, size, 2}, paint);
    c.fillRect({x + size / 2 - 1, y, 2, size}, paint);
}

void minus(gfx::Canvas& c, core::Rect box, gfx::Paint paint) {
    int size = std::min(box.w, box.h) & ~1;
    c.fillRect({box.x + (box.w - size) / 2, box.y + box.h / 2 - 1, size, 2}, paint);
}

}  // namespace ui::draw
