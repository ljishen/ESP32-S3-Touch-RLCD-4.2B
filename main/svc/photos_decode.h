// Reads a JPEG or PNG file into a small greyscale image. Internal to svc::photos.
#pragma once

#include <cstdint>
#include <cstdlib>
#include <memory>
#include <string>

namespace svc::photos {

// Larger pictures are refused before any pixel is decoded.
inline constexpr uint64_t kMaxPixels = 12'000'000;
// What a decode through stb_image (PNG, progressive JPEG) may allocate. It holds the
// whole picture several times over, so this is what bounds those formats: about
// 0.8 megapixels in colour (1024 x 768). Baseline JPEG goes through TJpgDec, which scales while
// decoding and needs well under 1 MB at any size.
inline constexpr uint64_t kWholeImageBudgetBytes = 5u * 1024 * 1024;

struct FreeDeleter {
    void operator()(void* p) const { std::free(p); }
};

// Allocated with malloc and checked, not std::vector: without exceptions a failed
// allocation of this size has to be a decode error, not an abort.
struct GreyImage {
    std::unique_ptr<uint8_t, FreeDeleter> pixels;  // width * height, 0 = black
    int width = 0;
    int height = 0;
};

// Decodes a picture for display at minWidth x minHeight: the EXIF orientation is
// applied, and the result covers at least the centre crop of that aspect, at the
// smallest size the decoder offers that is still minWidth x minHeight or more
// (a smaller picture comes back whole). gfx::resizeGrey does the final crop and fit.
// `path` is a real file-system path. On failure returns false and sets `error`.
bool decodeGrey(const std::string& path, int minWidth, int minHeight, GreyImage& out,
                std::string& error);

}  // namespace svc::photos
