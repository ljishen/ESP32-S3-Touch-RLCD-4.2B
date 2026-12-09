#include <algorithm>
#include <cstdint>
#include <vector>

#include "gfx/dither.h"
#include "test.h"

namespace {

int inkCount(const std::vector<uint8_t>& bits) {
    int count = 0;
    for (uint8_t byte : bits) count += __builtin_popcount(byte);
    return count;
}

// Buffers are exactly as large as documented, so the sanitizer build catches any
// read or write past either end.
std::vector<uint8_t> dither(const std::vector<uint8_t>& grey, int width, int height, gfx::Dither method) {
    std::vector<uint8_t> bits(static_cast<size_t>((width + 7) / 8) * height, 0xAA);
    gfx::ditherGrey(grey.data(), width, height, bits.data(), method);
    return bits;
}

const gfx::Dither kMethods[] = {gfx::Dither::Atkinson, gfx::Dither::FloydSteinberg};

}  // namespace

TEST(dither_flat_white_and_black) {
    const int width = 53;  // not a multiple of 8: the padding bits must stay clear
    const int height = 17;
    for (gfx::Dither method : kMethods) {
        CHECK_EQ(inkCount(dither(std::vector<uint8_t>(width * height, 255), width, height, method)), 0);
        CHECK_EQ(inkCount(dither(std::vector<uint8_t>(width * height, 0), width, height, method)), width * height);
    }
}

TEST(dither_keeps_the_mean_of_a_ramp) {
    const int width = 256;
    const int height = 96;
    std::vector<uint8_t> grey(width * height);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) grey[y * width + x] = static_cast<uint8_t>(x);
    }
    for (gfx::Dither method : kMethods) {
        const std::vector<uint8_t> bits = dither(grey, width, height, method);
        const double ink = static_cast<double>(inkCount(bits)) / (width * height);
        CHECK(ink > 0.48 && ink < 0.52);
        // And locally: each quarter of the ramp is as dark as its grey says.
        for (int quarter = 0; quarter < 4; ++quarter) {
            int count = 0;
            for (int y = 0; y < height; ++y) {
                for (int x = quarter * 64; x < quarter * 64 + 64; ++x) count += (bits[y * 32 + x / 8] >> (7 - x % 8)) & 1;
            }
            const double expected = 1.0 - (quarter * 64 + 31.5) / 255.0;
            const double got = static_cast<double>(count) / (64 * height);
            // Atkinson drops a quarter of the error, so its ends are pushed outward.
            const double tolerance = method == gfx::Dither::Atkinson ? 0.13 : 0.03;
            CHECK(got > expected - tolerance && got < expected + tolerance);
        }
    }
}

TEST(dither_mid_grey_is_half_ink) {
    for (gfx::Dither method : kMethods) {
        const double ink = inkCount(dither(std::vector<uint8_t>(200 * 100, 128), 200, 100, method)) / 20000.0;
        CHECK(ink > 0.47 && ink < 0.53);
    }
}

TEST(dither_tiny_and_odd_sizes) {
    const int sizes[][2] = {{1, 1}, {1, 7}, {7, 1}, {2, 2}, {3, 5}, {13, 5}, {100, 75}, {400, 3}};
    for (const auto& size : sizes) {
        std::vector<uint8_t> grey(static_cast<size_t>(size[0]) * size[1]);
        for (size_t i = 0; i < grey.size(); ++i) grey[i] = static_cast<uint8_t>(i * 37);
        for (gfx::Dither method : kMethods) {
            const std::vector<uint8_t> bits = dither(grey, size[0], size[1], method);
            // Padding bits are clear in every row.
            const int stride = (size[0] + 7) / 8;
            const uint8_t padding = static_cast<uint8_t>(0xFF >> (size[0] % 8 == 0 ? 8 : size[0] % 8));
            for (int y = 0; y < size[1]; ++y) CHECK_EQ(bits[y * stride + stride - 1] & padding, 0);
        }
    }
}

TEST(auto_levels_stretches_and_survives_flat_input) {
    std::vector<uint8_t> grey(100 * 100);
    for (size_t i = 0; i < grey.size(); ++i) grey[i] = static_cast<uint8_t>(100 + i % 51);
    gfx::autoLevels(grey.data(), 100, 100, 1.0f);
    int low = 255;
    int high = 0;
    for (uint8_t v : grey) {
        low = std::min<int>(low, v);
        high = std::max<int>(high, v);
    }
    CHECK_EQ(low, 0);
    CHECK_EQ(high, 255);

    std::vector<uint8_t> flat(64, 90);
    gfx::autoLevels(flat.data(), 8, 8, 1.0f);
    CHECK_EQ(static_cast<int>(flat[0]), 90);
    // The panel gamma lifts mid-tones and leaves the ends alone.
    std::vector<uint8_t> ramp(256);
    for (int i = 0; i < 256; ++i) ramp[i] = static_cast<uint8_t>(i);
    gfx::autoLevels(ramp.data(), 256, 1);
    CHECK(ramp[128] > 128);
    CHECK(ramp[1] <= 8 && ramp[254] >= 250);
}

TEST(resize_grey_averages_crops_and_enlarges) {
    // 8 x 8 -> 4 x 4: every output pixel is the mean of a 2 x 2 block.
    std::vector<uint8_t> src(64);
    for (int y = 0; y < 8; ++y) {
        for (int x = 0; x < 8; ++x) src[y * 8 + x] = static_cast<uint8_t>((x % 2) * 100 + (y / 2) * 20);
    }
    std::vector<uint8_t> dst(16);
    gfx::resizeGrey(src.data(), 8, 8, dst.data(), 4, 4);
    for (int y = 0; y < 4; ++y) {
        for (int x = 0; x < 4; ++x) CHECK_EQ(static_cast<int>(dst[y * 4 + x]), 50 + y * 20);
    }

    // 12 x 4 -> 4 x 4 keeps the centre 4 columns only.
    std::vector<uint8_t> wide(48, 0);
    for (int y = 0; y < 4; ++y) {
        for (int x = 4; x < 8; ++x) wide[y * 12 + x] = 200;
    }
    gfx::resizeGrey(wide.data(), 12, 4, dst.data(), 4, 4);
    for (uint8_t v : dst) CHECK_EQ(static_cast<int>(v), 200);
    // 4 x 12 -> 4 x 4 keeps the centre 4 rows only.
    std::vector<uint8_t> tall(48, 0);
    for (int i = 16; i < 32; ++i) tall[i] = 77;
    gfx::resizeGrey(tall.data(), 4, 12, dst.data(), 4, 4);
    for (uint8_t v : dst) CHECK_EQ(static_cast<int>(v), 77);

    // 2 x 2 -> 4 x 4 repeats pixels.
    const uint8_t small[] = {10, 20, 30, 40};
    gfx::resizeGrey(small, 2, 2, dst.data(), 4, 4);
    CHECK_EQ(static_cast<int>(dst[0]), 10);
    CHECK_EQ(static_cast<int>(dst[3]), 20);
    CHECK_EQ(static_cast<int>(dst[12]), 30);
    CHECK_EQ(static_cast<int>(dst[15]), 40);

    // Non-integer ratio, exact-size buffers (sanitizer), flat input stays flat.
    std::vector<uint8_t> odd(37 * 23, 123);
    std::vector<uint8_t> out(10 * 7);
    gfx::resizeGrey(odd.data(), 37, 23, out.data(), 10, 7);
    for (uint8_t v : out) CHECK_EQ(static_cast<int>(v), 123);
}
