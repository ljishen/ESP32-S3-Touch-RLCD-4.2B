// Internal to gfx: the span writer every primitive ends in. Shapes compute, per
// row, the run of pixels whose centres they cover, and hand it to Target::span,
// which clips once and writes whole bytes.
#pragma once

#include <cstdint>
#include <cstring>

#include "gfx/canvas.h"

namespace gfx::raster {

// 4x4 Bayer thresholds; a pixel is ink when its threshold is below the tone level.
inline constexpr uint8_t kBayer[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};

// A paint resolved for one row: new = (old & ~(mask & clear)) ^ (mask & flip).
// The dither period divides 8, so one byte describes the whole row.
struct RowOp {
    uint8_t clear;
    uint8_t flip;
    void apply(uint8_t& byte, uint8_t mask) const {
        byte = static_cast<uint8_t>((byte & ~(mask & clear)) ^ (mask & flip));
    }
};

constexpr uint8_t tonePattern(int level, int y) {
    uint8_t bits = 0;
    for (int x = 0; x < 8; ++x)
        if (kBayer[y & 3][x & 3] < level) bits |= static_cast<uint8_t>(0x80 >> x);
    return bits;
}

inline RowOp rowOp(Paint p, int y) {
    const uint8_t pattern = p.mode >= Paint::Mode::Tone ? tonePattern(p.level > 16 ? 16 : p.level, y) : 0;
    switch (p.mode) {
        case Paint::Mode::Invert: return {0x00, 0xFF};
        case Paint::Mode::Tone: return {0xFF, pattern};
        case Paint::Mode::AddInk: return {pattern, pattern};
        case Paint::Mode::AddPaper: return {pattern, 0x00};
        default: return {0xFF, static_cast<uint8_t>(p.level ? 0xFF : 0x00)};
    }
}

// Writes pixels [x0, x1) of one row. The caller has clipped; x0 < x1.
inline void fillSpan(uint8_t* row, int x0, int x1, RowOp op) {
    int first = x0 >> 3, last = (x1 - 1) >> 3;
    uint8_t leftMask = static_cast<uint8_t>(0xFF >> (x0 & 7));
    uint8_t rightMask = static_cast<uint8_t>(0xFF << (7 - ((x1 - 1) & 7)));
    if (first == last) {
        op.apply(row[first], leftMask & rightMask);
        return;
    }
    op.apply(row[first], leftMask);
    if (op.clear == 0xFF) {
        std::memset(row + first + 1, op.flip, static_cast<size_t>(last - first - 1));
    } else {
        // Words in the middle: a dim covers the whole screen on every frame of a transition.
        int i = first + 1;
        for (; i < last && (reinterpret_cast<uintptr_t>(row + i) & 3) != 0; ++i) op.apply(row[i], 0xFF);
        const uint32_t keep = ~(op.clear * 0x01010101u), flip = op.flip * 0x01010101u;
        using Word = uint32_t __attribute__((may_alias));
        for (; i + 4 <= last; i += 4) {
            auto* word = reinterpret_cast<Word*>(row + i);
            *word = (*word & keep) ^ flip;
        }
        for (; i < last; ++i) op.apply(row[i], 0xFF);
    }
    op.apply(row[last], rightMask);
}

// The canvas buffer with its device-space clip.
struct Target {
    uint8_t* data;
    int stride;
    Rect clip;

    void span(int y, int x0, int x1, Paint p) const {
        if (y < clip.y || y >= clip.bottom()) return;
        if (x0 < clip.x) x0 = clip.x;
        if (x1 > clip.right()) x1 = clip.right();
        if (x0 < x1) fillSpan(data + y * stride, x0, x1, rowOp(p, y));
    }

    void fill(Rect r, Paint p) const {
        r = r.intersect(clip);
        for (int y = r.y; y < r.bottom(); ++y) fillSpan(data + y * stride, r.x, r.right(), rowOp(p, y));
    }
};

}  // namespace gfx::raster
