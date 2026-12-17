// 1-bit drawing surface. Row-major, MSB = leftmost pixel, bit 1 = ink (black).
// All coordinates are local to the current origin and clipped to the current clip.
#pragma once

#include <cstdint>
#include <string_view>

#include "core/geom.h"
#include "gfx/font.h"

namespace gfx {

using core::Point;
using core::Rect;
using core::Size;

// How pixels are written.
struct Paint {
    enum class Mode : uint8_t { Solid, Invert, Tone, AddInk, AddPaper };
    Mode mode;
    uint8_t level;  // Solid: 0 paper, 1 ink. The others but Invert: sixteenths 0..16 (4x4 ordered dither).

    static constexpr Paint paper() { return {Mode::Solid, 0}; }
    static constexpr Paint ink() { return {Mode::Solid, 1}; }
    static constexpr Paint invert() { return {Mode::Invert, 0}; }
    // Dither anchored to device coordinates. Opaque: writes both ink and paper pixels.
    static constexpr Paint tone(int sixteenths) { return {Mode::Tone, static_cast<uint8_t>(sixteenths)}; }
    // The same dither over what is there: that share of the pixels turns to ink (to paper), the rest stay.
    static constexpr Paint addInk(int sixteenths) { return {Mode::AddInk, static_cast<uint8_t>(sixteenths)}; }
    static constexpr Paint addPaper(int sixteenths) { return {Mode::AddPaper, static_cast<uint8_t>(sixteenths)}; }
};
inline constexpr Paint kInk = Paint::ink();
inline constexpr Paint kPaper = Paint::paper();

// A read-only 1-bit image: MSB = leftmost, 1 = ink, rows padded to whole bytes, or
// with `packed` one row straight after the other (the glyphs of a font are, which
// saves their padding). drawBitmap and drawBitmapOpaque read both layouts,
// drawBitmapScaled only the padded one.
struct Bitmap {
    const uint8_t* data;
    uint16_t width;
    uint16_t height;
    bool packed = false;
    constexpr int stride() const { return (width + 7) / 8; }
};

enum class Align : uint8_t { Left, Center, Right };

// fillPolygon works on the stack; polygons with more vertices are not drawn.
inline constexpr int kMaxPolygonPoints = 32;

class Canvas {
public:
    Canvas(int width, int height);  // owns its buffer; cleared to paper
    ~Canvas();
    Canvas(const Canvas&) = delete;
    Canvas& operator=(const Canvas&) = delete;

    int width() const { return width_; }
    int height() const { return height_; }
    int stride() const { return stride_; }
    uint8_t* data() { return data_; }
    const uint8_t* data() const { return data_; }
    Bitmap asBitmap() const;

    // State: origin and clip, with a small fixed stack (depth 16).
    void save();
    void restore();
    void translate(int dx, int dy);
    void clip(Rect local);       // intersects with the current clip
    Rect clipBounds() const;     // current clip in local coordinates
    Point origin() const;        // device position of local (0,0)
    void resetState();           // origin (0,0), clip = whole canvas, empty stack

    // Fills
    void clear(Paint p = kPaper);                 // whole canvas, ignores clip
    void pixel(int x, int y, Paint p = kInk);
    bool get(int x, int y) const;                 // device coordinates, false outside
    void fillRect(Rect r, Paint p = kInk);
    void strokeRect(Rect r, Paint p = kInk, int thickness = 1);  // inside the rect
    void fillRoundRect(Rect r, int radius, Paint p = kInk);
    void strokeRoundRect(Rect r, int radius, Paint p = kInk, int thickness = 1);
    // Float centres: a circle of even diameter is centred on a pixel corner (x.0),
    // one of odd diameter on a pixel centre (x.5). The stroke lies inside the radius.
    void fillCircle(float cx, float cy, float radius, Paint p = kInk);
    void strokeCircle(float cx, float cy, float radius, Paint p = kInk, float thickness = 1);
    // Superellipse (n = 5) inscribed in r: the app-icon shape.
    void fillSquircle(Rect r, Paint p = kInk);
    void strokeSquircle(Rect r, Paint p = kInk, int thickness = 1);
    void hline(int x, int y, int w, Paint p = kInk);
    void vline(int x, int y, int h, Paint p = kInk);
    // Thick segment with float endpoints (pixel centres at .5), round or butt caps.
    void line(float x0, float y0, float x1, float y1, Paint p = kInk, float thickness = 1,
              bool roundCaps = true);
    // Ring segment centred on (cx, cy): radius is the centre line of the stroke.
    // Angles in degrees, 0 = 12 o'clock, clockwise positive.
    void arc(float cx, float cy, float radius, float thickness, float startDeg, float sweepDeg,
             Paint p = kInk, bool roundCaps = true);
    // Vertices name pixels (their centres); edges and vertices belong to the shape.
    void fillTriangle(Point a, Point b, Point c, Paint p = kInk);
    void fillPolygon(const Point* points, int count, Paint p = kInk);  // even-odd

    // Bitmaps
    // Masked: bits set in the bitmap are drawn with `p`, clear bits are left alone.
    void drawBitmap(const Bitmap& b, int x, int y, Paint p = kInk);
    // Opaque: writes both colours; `inverted` swaps them.
    void drawBitmapOpaque(const Bitmap& b, int x, int y, bool inverted = false);
    // Opaque, scaled to dst with area averaging and a 50 % threshold. A packed
    // bitmap (a glyph) is not drawn.
    void drawBitmapScaled(const Bitmap& b, Rect src, Rect dst, bool inverted = false);
    // Copies a region of another canvas (opaque). Scaled variant as above.
    void blit(const Canvas& src, Rect srcRect, Point dst);
    void blitScaled(const Canvas& src, Rect srcRect, Rect dst);

    // Text. (x, y) is the top-left of the line box. Returns the advance in pixels.
    int drawText(std::string_view utf8, int x, int y, const Font& font, Paint p = kInk);
    // Lays text out in a box: wraps at spaces and between CJK characters, honours '\n',
    // at most maxLines lines (0 = as many as fit), ellipsis on the last line if cut.
    // Lines are centred vertically when the box is taller than the text and
    // `centerVertically` is set. Returns the height used.
    int drawTextBox(Rect box, std::string_view utf8, const Font& font, Align align = Align::Left,
                    Paint p = kInk, int maxLines = 1, bool centerVertically = true);
    // Height drawTextBox would use for the given width.
    static int measureTextBox(int width, std::string_view utf8, const Font& font, int maxLines = 0);

private:
    struct State {
        Point origin;
        Rect clip;  // device coordinates
    };
    int width_;
    int height_;
    int stride_;
    uint8_t* data_;
    State state_;
    State stack_[16];
    int depth_ = 0;
};

}  // namespace gfx
