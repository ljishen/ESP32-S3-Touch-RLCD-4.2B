// Canvas state, rectangle fills and bitmap blits. Curved shapes are in shapes.cpp,
// text in text.cpp.
#include "gfx/canvas.h"

#include <bit>
#include <cstdlib>
#include <cstring>

#include "gfx/raster.h"

namespace gfx {

namespace {

// Eight source bits starting at bit `x` of a row (x may be negative or run past
// the row); bits outside the row's bytes read as zero.
inline uint8_t fetch8(const uint8_t* row, int stride, int x) {
    int i = x >> 3, shift = x & 7;
    unsigned hi = (i >= 0 && i < stride) ? row[i] : 0;
    unsigned lo = (i + 1 >= 0 && i + 1 < stride) ? row[i + 1] : 0;
    return static_cast<uint8_t>(((hi << 8 | lo) << shift) >> 8);
}

// Walks the destination bytes covered by `dst` (device, already clipped) and
// calls write(dstByte, srcBits, mask, rowState): srcBits are the bitmap's pixels
// aligned to that byte, mask selects the pixels inside dst, rowState is what
// perRow(deviceY) returned for the row. srcOrigin is the bitmap pixel that lands
// on dst's top-left.
template <typename PerRow, typename Write>
void blitRows(const raster::Target& t, const Bitmap& b, Rect dst, Point srcOrigin, PerRow perRow,
              Write write) {
    int first = dst.x >> 3, last = (dst.right() - 1) >> 3;
    uint8_t leftMask = static_cast<uint8_t>(0xFF >> (dst.x & 7));
    uint8_t rightMask = static_cast<uint8_t>(0xFF << (7 - ((dst.right() - 1) & 7)));
    // Bitmap x of the first pixel of destination byte `first`.
    int srcX = srcOrigin.x - (dst.x & 7);
    int srcStride = b.stride();
    for (int row = 0; row < dst.h; ++row) {
        const uint8_t* src = b.data + (srcOrigin.y + row) * srcStride;
        uint8_t* out = t.data + (dst.y + row) * t.stride;
        auto rowState = perRow(dst.y + row);
        for (int i = first; i <= last; ++i) {
            uint8_t mask = 0xFF;
            if (i == first) mask &= leftMask;
            if (i == last) mask &= rightMask;
            write(out[i], fetch8(src, srcStride, srcX + (i - first) * 8), mask, rowState);
        }
    }
}

// Clips a blit of `src` (a region of b) placed at device `at`. Returns the device
// rect to write and sets srcOrigin to the bitmap pixel at its top-left.
Rect clipBlit(const raster::Target& t, const Bitmap& b, Rect src, Point at, Point& srcOrigin) {
    Rect inside = src.intersect({0, 0, b.width, b.height});
    Rect dst = Rect{at.x + inside.x - src.x, at.y + inside.y - src.y, inside.w, inside.h}.intersect(t.clip);
    srcOrigin = {src.x + dst.x - at.x, src.y + dst.y - at.y};
    return dst;
}

void blitOpaque(const raster::Target& t, const Bitmap& b, Rect src, Point at, bool inverted) {
    Point srcOrigin;
    Rect dst = clipBlit(t, b, src, at, srcOrigin);
    if (dst.empty()) return;
    uint8_t flip = inverted ? 0xFF : 0x00;
    blitRows(
        t, b, dst, srcOrigin, [flip](int) { return flip; },
        [](uint8_t& out, uint8_t bits, uint8_t mask, uint8_t rowFlip) {
            out = static_cast<uint8_t>((out & ~mask) | ((bits ^ rowFlip) & mask));
        });
}

// Ink pixels in [x0, x1) of one bitmap row.
int countInk(const uint8_t* row, int x0, int x1) {
    int first = x0 >> 3, last = (x1 - 1) >> 3;
    unsigned leftMask = 0xFFu >> (x0 & 7);
    unsigned rightMask = (0xFFu << (7 - ((x1 - 1) & 7))) & 0xFF;
    if (first == last) return std::popcount(row[first] & leftMask & rightMask);
    int n = std::popcount(row[first] & leftMask) + std::popcount(row[last] & rightMask);
    for (int i = first + 1; i < last; ++i) n += std::popcount(static_cast<unsigned>(row[i]));
    return n;
}

void blitScaledOpaque(const raster::Target& t, const Bitmap& b, Rect src, Rect dst, bool inverted) {
    src = src.intersect({0, 0, b.width, b.height});
    Rect out = dst.intersect(t.clip);
    if (src.empty() || out.empty()) return;

    // Each destination pixel averages a box of source pixels. Boxes partition the
    // source when shrinking and collapse to one pixel (nearest) when enlarging.
    auto boxStart = [](int i, int srcLen, int dstLen) { return i * srcLen / dstLen; };
    auto boxEnd = [&](int i, int srcLen, int dstLen) {
        int end = (i + 1) * srcLen / dstLen, start = boxStart(i, srcLen, dstLen);
        return end > start ? end : start + 1;
    };
    // Column boxes are the same for every row; computing them once keeps the
    // divisions out of the pixel loop.
    auto* columns = static_cast<uint16_t*>(std::malloc(sizeof(uint16_t) * 2 * static_cast<size_t>(out.w)));
    if (!columns) return;
    for (int i = 0; i < out.w; ++i) {
        int dx = out.x + i - dst.x;
        columns[2 * i] = static_cast<uint16_t>(src.x + boxStart(dx, src.w, dst.w));
        columns[2 * i + 1] = static_cast<uint16_t>(src.x + boxEnd(dx, src.w, dst.w));
    }
    int srcStride = b.stride();
    for (int y = out.y; y < out.bottom(); ++y) {
        int dy = y - dst.y;
        int y0 = src.y + boxStart(dy, src.h, dst.h), y1 = src.y + boxEnd(dy, src.h, dst.h);
        uint8_t* row = t.data + y * t.stride;
        for (int i = 0; i < out.w; ++i) {
            int x0 = columns[2 * i], x1 = columns[2 * i + 1];
            int ink = 0;
            for (int sy = y0; sy < y1; ++sy) ink += countInk(b.data + sy * srcStride, x0, x1);
            bool on = (2 * ink >= (x1 - x0) * (y1 - y0)) != inverted;
            int x = out.x + i;
            uint8_t bit = static_cast<uint8_t>(0x80 >> (x & 7));
            row[x >> 3] = static_cast<uint8_t>(on ? row[x >> 3] | bit : row[x >> 3] & ~bit);
        }
    }
    std::free(columns);
}

}  // namespace

Canvas::Canvas(int width, int height)
    : width_(width), height_(height), stride_((width + 7) / 8) {
    data_ = static_cast<uint8_t*>(std::calloc(static_cast<size_t>(stride_) * height_, 1));
    // Without a buffer the canvas has no area, so the clip rejects every draw.
    if (!data_) width_ = height_ = stride_ = 0;
    resetState();
}

Canvas::~Canvas() { std::free(data_); }

Bitmap Canvas::asBitmap() const {
    return {data_, static_cast<uint16_t>(width_), static_cast<uint16_t>(height_)};
}

void Canvas::save() {
    if (depth_ < static_cast<int>(sizeof(stack_) / sizeof(stack_[0]))) stack_[depth_] = state_;
    // Counted even when the stack is full so the matching restore() stays paired.
    ++depth_;
}

void Canvas::restore() {
    if (depth_ == 0) return;
    --depth_;
    if (depth_ < static_cast<int>(sizeof(stack_) / sizeof(stack_[0]))) state_ = stack_[depth_];
}

void Canvas::translate(int dx, int dy) { state_.origin = state_.origin + Point{dx, dy}; }

void Canvas::clip(Rect local) {
    state_.clip = state_.clip.intersect(local.offset(state_.origin.x, state_.origin.y));
}

Rect Canvas::clipBounds() const { return state_.clip.offset(-state_.origin.x, -state_.origin.y); }

Point Canvas::origin() const { return state_.origin; }

void Canvas::resetState() {
    state_ = {{0, 0}, {0, 0, width_, height_}};
    depth_ = 0;
}

void Canvas::clear(Paint p) {
    raster::Target{data_, stride_, {0, 0, width_, height_}}.fill({0, 0, width_, height_}, p);
}

void Canvas::pixel(int x, int y, Paint p) { fillRect({x, y, 1, 1}, p); }

bool Canvas::get(int x, int y) const {
    if (x < 0 || y < 0 || x >= width_ || y >= height_) return false;
    return data_[y * stride_ + (x >> 3)] & (0x80 >> (x & 7));
}

void Canvas::fillRect(Rect r, Paint p) {
    raster::Target{data_, stride_, state_.clip}.fill(r.offset(state_.origin.x, state_.origin.y), p);
}

void Canvas::strokeRect(Rect r, Paint p, int thickness) {
    if (r.empty() || thickness <= 0) return;
    if (2 * thickness >= r.w || 2 * thickness >= r.h) return fillRect(r, p);
    // Four bars that do not overlap, so Invert touches each pixel once.
    fillRect({r.x, r.y, r.w, thickness}, p);
    fillRect({r.x, r.bottom() - thickness, r.w, thickness}, p);
    fillRect({r.x, r.y + thickness, thickness, r.h - 2 * thickness}, p);
    fillRect({r.right() - thickness, r.y + thickness, thickness, r.h - 2 * thickness}, p);
}

void Canvas::hline(int x, int y, int w, Paint p) { fillRect({x, y, w, 1}, p); }

void Canvas::vline(int x, int y, int h, Paint p) { fillRect({x, y, 1, h}, p); }

void Canvas::drawBitmap(const Bitmap& b, int x, int y, Paint p) {
    raster::Target t{data_, stride_, state_.clip};
    Point srcOrigin;
    Rect dst = clipBlit(t, b, {0, 0, b.width, b.height}, state_.origin + Point{x, y}, srcOrigin);
    if (dst.empty()) return;
    blitRows(
        t, b, dst, srcOrigin, [p](int deviceY) { return raster::rowOp(p, deviceY); },
        [](uint8_t& out, uint8_t bits, uint8_t mask, raster::RowOp op) { op.apply(out, bits & mask); });
}

void Canvas::drawBitmapOpaque(const Bitmap& b, int x, int y, bool inverted) {
    blitOpaque({data_, stride_, state_.clip}, b, {0, 0, b.width, b.height}, state_.origin + Point{x, y},
               inverted);
}

void Canvas::drawBitmapScaled(const Bitmap& b, Rect src, Rect dst, bool inverted) {
    blitScaledOpaque({data_, stride_, state_.clip}, b, src, dst.offset(state_.origin.x, state_.origin.y),
                     inverted);
}

void Canvas::blit(const Canvas& src, Rect srcRect, Point dst) {
    blitOpaque({data_, stride_, state_.clip}, src.asBitmap(), srcRect, state_.origin + dst, false);
}

void Canvas::blitScaled(const Canvas& src, Rect srcRect, Rect dst) {
    drawBitmapScaled(src.asBitmap(), srcRect, dst, false);
}

}  // namespace gfx
