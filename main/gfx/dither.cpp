#include "gfx/dither.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace gfx {

void resizeGrey(const uint8_t* src, int srcWidth, int srcHeight, uint8_t* dst, int dstWidth,
                int dstHeight) {
    if (srcWidth <= 0 || srcHeight <= 0 || dstWidth <= 0 || dstHeight <= 0) return;

    // Centre crop to the destination aspect, in whole source pixels.
    int cropWidth = srcWidth;
    int cropHeight = srcHeight;
    if (static_cast<int64_t>(srcWidth) * dstHeight > static_cast<int64_t>(srcHeight) * dstWidth) {
        cropWidth = std::max<int>(1, static_cast<int64_t>(srcHeight) * dstWidth / dstHeight);
    } else {
        cropHeight = std::max<int>(1, static_cast<int64_t>(srcWidth) * dstHeight / dstWidth);
    }
    const int cropLeft = (srcWidth - cropWidth) / 2;
    const int cropTop = (srcHeight - cropHeight) / 2;

    // Spans are 16.16 fixed point in crop coordinates. A destination pixel covers
    // [i * step, (i + 1) * step); source pixels at the ends count by the covered fraction.
    // The same code enlarges: a span shorter than one pixel just repeats that pixel.
    const uint64_t stepX = (static_cast<uint64_t>(cropWidth) << 16) / dstWidth;
    const uint64_t stepY = (static_cast<uint64_t>(cropHeight) << 16) / dstHeight;

    // Coverage of source index `i` by [begin, end), 0..65536.
    auto coverage = [](uint64_t begin, uint64_t end, int i) -> uint32_t {
        const uint64_t lo = std::max(begin, static_cast<uint64_t>(i) << 16);
        const uint64_t hi = std::min(end, (static_cast<uint64_t>(i) + 1) << 16);
        return hi > lo ? static_cast<uint32_t>(hi - lo) : 0;
    };

    std::vector<uint64_t> column(dstWidth);
    for (int dy = 0; dy < dstHeight; ++dy) {
        const uint64_t y0 = dy * stepY;
        const uint64_t y1 = std::max(y0 + 1, (dy + 1) * stepY);
        std::fill(column.begin(), column.end(), 0);
        uint64_t weightY = 0;
        for (int sy = static_cast<int>(y0 >> 16); sy < cropHeight && (static_cast<uint64_t>(sy) << 16) < y1; ++sy) {
            const uint32_t wy = coverage(y0, y1, sy);
            if (wy == 0) continue;
            weightY += wy;
            const uint8_t* row = src + static_cast<size_t>(cropTop + sy) * srcWidth + cropLeft;
            for (int dx = 0; dx < dstWidth; ++dx) {
                const uint64_t x0 = dx * stepX;
                const uint64_t x1 = std::max(x0 + 1, (dx + 1) * stepX);
                uint64_t sum = 0;
                uint64_t weightX = 0;
                for (int sx = static_cast<int>(x0 >> 16); sx < cropWidth && (static_cast<uint64_t>(sx) << 16) < x1; ++sx) {
                    const uint32_t wx = coverage(x0, x1, sx);
                    sum += static_cast<uint64_t>(row[sx]) * wx;
                    weightX += wx;
                }
                // Row mean in 8.8 so the vertical pass keeps some fraction.
                column[dx] += (weightX ? (sum << 8) / weightX : 0) * wy;
            }
        }
        for (int dx = 0; dx < dstWidth; ++dx) {
            const uint64_t mean = weightY ? (column[dx] / weightY + 128) >> 8 : 0;
            dst[static_cast<size_t>(dy) * dstWidth + dx] = static_cast<uint8_t>(std::min<uint64_t>(mean, 255));
        }
    }
}

void autoLevels(uint8_t* grey, int width, int height, float gamma) {
    const size_t count = static_cast<size_t>(std::max(width, 0)) * std::max(height, 0);
    if (count == 0) return;
    uint32_t histogram[256] = {};
    for (size_t i = 0; i < count; ++i) ++histogram[grey[i]];

    // Percentiles instead of min/max so a few specular pixels or a black border
    // do not decide the whole picture's contrast.
    const size_t tail = count / 100;
    int low = 0;
    int high = 255;
    for (size_t seen = 0; low < 255 && (seen += histogram[low]) <= tail;) ++low;
    for (size_t seen = 0; high > 0 && (seen += histogram[high]) <= tail;) --high;
    if (high <= low) {
        low = 0;
        high = 255;
    }

    uint8_t lut[256];
    for (int v = 0; v < 256; ++v) {
        const float t = std::clamp(static_cast<float>(v - low) / static_cast<float>(high - low), 0.0f, 1.0f);
        lut[v] = static_cast<uint8_t>(std::lround(std::pow(t, gamma) * 255.0f));
    }
    for (size_t i = 0; i < count; ++i) grey[i] = lut[grey[i]];
}

namespace {

struct Tap {
    int8_t dx;
    int8_t dy;
    int8_t weight;
};

// Weights are in units of the divisor; Atkinson's six taps sum to 6/8 by design.
constexpr Tap kAtkinson[] = {{1, 0, 1}, {2, 0, 1}, {-1, 1, 1}, {0, 1, 1}, {1, 1, 1}, {0, 2, 1}};
constexpr Tap kFloydSteinberg[] = {{1, 0, 7}, {-1, 1, 3}, {0, 1, 5}, {1, 1, 1}};

}  // namespace

void ditherGrey(const uint8_t* grey, int width, int height, uint8_t* out, Dither method) {
    if (width <= 0 || height <= 0) return;
    const int stride = (width + 7) / 8;
    std::memset(out, 0, static_cast<size_t>(stride) * height);

    const bool atkinson = method == Dither::Atkinson;
    const Tap* taps = atkinson ? kAtkinson : kFloydSteinberg;
    const int tapCount = atkinson ? 6 : 4;
    const int divisor = atkinson ? 8 : 16;

    // Error for this row and the two below, in sixteenths of a grey level. Two
    // cells of padding on each side absorb the taps that fall off the edges, so
    // the inner loop needs no bounds checks and never writes outside.
    constexpr int kPad = 2;
    constexpr int kScale = 16;
    const int rowLength = width + 2 * kPad;
    std::vector<int32_t> errors(static_cast<size_t>(rowLength) * 3, 0);
    int32_t* rows[3] = {errors.data(), errors.data() + rowLength, errors.data() + 2 * rowLength};

    for (int y = 0; y < height; ++y) {
        // Serpentine: alternate direction each row so the error does not always
        // drift the same way, which shows as diagonal worms.
        const bool forward = (y & 1) == 0;
        const int direction = forward ? 1 : -1;
        const uint8_t* in = grey + static_cast<size_t>(y) * width;
        uint8_t* bits = out + static_cast<size_t>(y) * stride;
        for (int i = 0; i < width; ++i) {
            const int x = forward ? i : width - 1 - i;
            const int32_t value = in[x] * kScale + rows[0][x + kPad];
            const bool white = value >= 128 * kScale;
            if (!white) bits[x >> 3] |= static_cast<uint8_t>(0x80 >> (x & 7));
            const int32_t error = value - (white ? 255 * kScale : 0);
            for (int t = 0; t < tapCount; ++t) {
                // Division truncates toward zero for both signs, so the rounding
                // has no bias toward black or white.
                rows[taps[t].dy][x + kPad + taps[t].dx * direction] += error * taps[t].weight / divisor;
            }
        }
        int32_t* done = rows[0];
        rows[0] = rows[1];
        rows[1] = rows[2];
        rows[2] = done;
        std::fill(done, done + rowLength, 0);
    }
}

}  // namespace gfx
