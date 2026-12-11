// Glyph lookup, single-line text and the line breaker behind drawTextBox.
#include <algorithm>

#include "core/utf8.h"
#include "gfx/canvas.h"
#include "gfx/font.h"

namespace gfx {

namespace {

using core::utf8::decodeNext;

// A code point no face has (a character outside GB 2312, say) takes the room of
// its neighbours, so lines and columns keep their shape: an ideograph's cell for
// CJK where the font has ideographs, a digit's width otherwise.
bool missingIsIdeograph(const Font& font, uint32_t c) {
    return core::utf8::isCjk(c) && font.glyph(0x4E2D) != nullptr;  // 中
}

int missingAdvance(const Font& font, uint32_t c) {
    const Glyph* like = font.glyph(missingIsIdeograph(font, c) ? 0x4E2D : '0');
    return like ? like->advance : font.lineHeight / 2;
}

int advanceOf(const Font& font, uint32_t c) {
    if (c < 0x20) return 0;
    const Glyph* g = font.glyph(c);
    return g ? g->advance : missingAdvance(font, c);
}

bool contains(std::u32string_view set, uint32_t c) { return set.find(static_cast<char32_t>(c)) != set.npos; }

// Punctuation that must stay with the character before it / after it.
bool cannotStartLine(uint32_t c) { return contains(U",.!?;:)]}%，。！？、；：）】》」』”’…·", c); }
bool cannotEndLine(uint32_t c) { return contains(U"([{（【《「『“‘", c); }

bool canBreakBetween(uint32_t prev, uint32_t next) {
    if (prev == ' ') return true;
    if (!core::utf8::isCjk(prev) && !core::utf8::isCjk(next)) return false;
    return !cannotStartLine(next) && !cannotEndLine(prev);
}

struct Line {
    size_t begin;
    size_t end;   // one past the last drawn byte (trailing spaces excluded)
    size_t next;  // where the following line starts
};

Line nextLine(std::string_view text, size_t begin, int maxWidth, const Font& font) {
    size_t i = begin, inkEnd = begin;
    size_t breakEnd = 0, breakNext = 0;
    bool haveBreak = false;
    uint32_t prev = 0;
    int width = 0;
    while (i < text.size()) {
        size_t at = i;
        uint32_t c = decodeNext(text, i);
        if (c == '\n') return {begin, inkEnd, i};
        if (c != ' ') {
            if (at > begin && canBreakBetween(prev, c)) {
                haveBreak = true;
                breakEnd = inkEnd;
                breakNext = at;
            }
            width += advanceOf(font, c);
            // A line always takes at least one character so layout makes progress.
            if (width > maxWidth && at > begin) return haveBreak ? Line{begin, breakEnd, breakNext} : Line{begin, at, at};
            inkEnd = i;
        } else {
            width += advanceOf(font, c);
        }
        prev = c;
    }
    return {begin, inkEnd, text.size()};
}

bool hasInk(std::string_view text) {
    return std::any_of(text.begin(), text.end(), [](char c) { return c != ' ' && c != '\n'; });
}

std::string_view ellipsisFor(const Font& font) { return font.glyph(0x2026) ? "\xE2\x80\xA6" : "..."; }

// The part of a cut last line that fits in front of the ellipsis.
std::string_view fitBeforeEllipsis(std::string_view text, int maxWidth, const Font& font) {
    size_t i = 0, inkEnd = 0;
    int width = 0;
    while (i < text.size()) {
        uint32_t c = decodeNext(text, i);
        if (c == '\n') break;
        width += advanceOf(font, c);
        if (width > maxWidth) break;
        if (c != ' ') inkEnd = i;
    }
    return text.substr(0, inkEnd);
}

int countLines(std::string_view text, int width, const Font& font, int limit) {
    int lines = 0;
    for (size_t pos = 0; pos < text.size() && (limit <= 0 || lines < limit); ++lines)
        pos = nextLine(text, pos, width, font).next;
    return lines;
}

}  // namespace

const Glyph* Font::glyph(uint32_t codePoint, const FontFace** face) const {
    for (const FontFace* f : faces) {
        if (!f) continue;
        // Last range starting at or before the code point.
        const GlyphRange* end = f->ranges + f->rangeCount;
        const GlyphRange* it = std::upper_bound(
            f->ranges, end, codePoint, [](uint32_t c, const GlyphRange& r) { return c < r.first; });
        if (it == f->ranges) continue;
        --it;
        if (codePoint - it->first >= it->count) continue;
        if (face) *face = f;
        return &f->glyphs[it->glyphIndex + (codePoint - it->first)];
    }
    return nullptr;
}

int Font::width(std::string_view utf8) const {
    int w = 0;
    for (size_t i = 0; i < utf8.size();) w += advanceOf(*this, decodeNext(utf8, i));
    return w;
}

int Canvas::drawText(std::string_view utf8, int x, int y, const Font& font, Paint p) {
    int pen = x;
    for (size_t i = 0; i < utf8.size();) {
        uint32_t c = decodeNext(utf8, i);
        if (c < 0x20) continue;
        const FontFace* face = nullptr;
        if (const Glyph* g = font.glyph(c, &face)) {
            // A face borrowed from another size keeps this font's baseline.
            int top = y + g->yOffset + font.ascent - face->ascent;
            drawBitmap({face->bitmaps + g->bitmapOffset, static_cast<uint16_t>(g->width), g->height, true}, pen + g->xOffset,
                       top, p);
            pen += g->advance;
        } else {
            // A hollow box standing on the baseline; for an ideograph a square the
            // size of a glyph's body, light enough not to look like a character.
            int advance = missingAdvance(font, c);
            int height = std::max(3, font.ascent * 3 / 4);
            Rect box{pen + 1, y + font.ascent - height, advance - 2, height};
            if (missingIsIdeograph(font, c)) {
                int side = advance * 5 / 8;
                box = {pen + (advance - side) / 2, y + font.ascent - advance * 3 / 4, side, side};
            }
            strokeRect(box, p);
            pen += advance;
        }
    }
    return pen - x;
}

int Canvas::drawTextBox(Rect box, std::string_view utf8, const Font& font, Align align, Paint p, int maxLines,
                        bool centerVertically) {
    int limit = maxLines > 0 ? maxLines : std::max(1, box.h / font.lineHeight);
    int lines = countLines(utf8, box.w, font, limit);
    int used = lines * font.lineHeight;
    int y = box.y + (centerVertically && box.h > used ? (box.h - used) / 2 : 0);

    size_t pos = 0;
    for (int n = 0; n < lines; ++n, y += font.lineHeight) {
        Line line = nextLine(utf8, pos, box.w, font);
        std::string_view run = utf8.substr(line.begin, line.end - line.begin);
        std::string_view tail;
        if (n == lines - 1 && hasInk(utf8.substr(line.next))) {
            tail = ellipsisFor(font);
            run = fitBeforeEllipsis(utf8.substr(line.begin), box.w - font.width(tail), font);
        }
        int width = font.width(run) + font.width(tail);
        int x = box.x;
        if (align == Align::Center) x += (box.w - width) / 2;
        if (align == Align::Right) x += box.w - width;
        x += drawText(run, x, y, font, p);
        drawText(tail, x, y, font, p);
        pos = line.next;
    }
    return used;
}

int Canvas::measureTextBox(int width, std::string_view utf8, const Font& font, int maxLines) {
    return countLines(utf8, width, font, maxLines) * font.lineHeight;
}

}  // namespace gfx
