#include "svc/photos_decode.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "hal/device.h"

// The two decoders are third-party code built with this project's warning flags
// switched off; this file is the only place that includes them.
#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#pragma GCC diagnostic ignored "-Wimplicit-fallthrough"
#pragma GCC diagnostic ignored "-Wcast-qual"
#pragma GCC diagnostic ignored "-Wshadow"
#pragma GCC diagnostic ignored "-Wconversion"
#pragma GCC diagnostic ignored "-Wold-style-cast"
#pragma GCC diagnostic ignored "-Wuseless-cast"
#pragma GCC diagnostic ignored "-Wdouble-promotion"
#endif
#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
// Decodes are serialised by the service, so the error string need not be per thread.
#define STBI_NO_THREAD_LOCALS
// A damaged file must end as a decode error, never as an abort on the device.
#define STBI_ASSERT(x) ((void)0)
// Plain malloc: on the device it places blocks of this size in PSRAM.
#define STBI_MALLOC(size) std::malloc(size)
#define STBI_REALLOC(pointer, size) std::realloc(pointer, size)
#define STBI_FREE(pointer) std::free(pointer)
#include "../../third_party/stb/stb_image.h"
#include "../../third_party/tjpgd/tjpgd.h"
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

namespace svc::photos {

namespace {

// Read 8 KB at a time into memory the card's DMA reaches. With stdio's own 128 bytes the
// card gets a command for every 512: a 12 MP photo of 2.3 MB took 10.2 s, and 4.1 s so.
struct File {
    static constexpr size_t kBufferBytes = 8192;

    explicit File(const std::string& path)
        : handle(std::fopen(path.c_str(), "rb")), buffer(static_cast<char*>(hal::sys::allocDma(kBufferBytes))) {
        if (handle && buffer) std::setvbuf(handle, buffer.get(), _IOFBF, kBufferBytes);
    }
    ~File() {
        if (handle) std::fclose(handle);
    }

    FILE* handle;
    std::unique_ptr<char, FreeDeleter> buffer;  // freed after the file is closed
};

struct Crop {
    int left;
    int top;
    int width;
    int height;
};

// The largest centred rectangle of aspect aspectW:aspectH inside width x height.
Crop centreCrop(int width, int height, int aspectW, int aspectH) {
    Crop crop{0, 0, width, height};
    if (static_cast<int64_t>(width) * aspectH > static_cast<int64_t>(height) * aspectW) {
        crop.width = std::max<int>(1, static_cast<int64_t>(height) * aspectW / aspectH);
        crop.left = (width - crop.width) / 2;
    } else {
        crop.height = std::max<int>(1, static_cast<int64_t>(width) * aspectH / aspectW);
        crop.top = (height - crop.height) / 2;
    }
    return crop;
}

// EXIF orientation (1..8) of a JPEG, 1 when there is none. Phones store portrait
// shots as landscape pixels plus this tag, so ignoring it shows them on their side.
int exifOrientation(FILE* file) {
    uint8_t head[4];
    std::rewind(file);
    if (std::fread(head, 1, 2, file) != 2 || head[0] != 0xFF || head[1] != 0xD8) return 1;
    for (int segment = 0; segment < 32; ++segment) {
        if (std::fread(head, 1, 4, file) != 4 || head[0] != 0xFF) return 1;
        const size_t length = static_cast<size_t>(head[2] << 8 | head[3]);
        // EXIF comes before the frame header; once that or the scan starts, stop.
        if (length < 2 || head[1] == 0xDA || (head[1] >= 0xC0 && head[1] <= 0xC2)) return 1;
        const long next = std::ftell(file) + static_cast<long>(length) - 2;
        uint8_t body[256];
        const size_t got = head[1] == 0xE1 ? std::fread(body, 1, std::min(length - 2, sizeof body), file) : 0;
        if (got >= 14 && std::memcmp(body, "Exif\0\0", 6) == 0) {
            // The orientation tag sits in the first directory, at the start of the block.
            const uint8_t* tiff = body + 6;
            const size_t size = got - 6;
            const bool little = tiff[0] == 'I';
            auto u16 = [&](size_t at) { return little ? tiff[at] | tiff[at + 1] << 8 : tiff[at] << 8 | tiff[at + 1]; };
            const size_t directory = static_cast<size_t>(little ? u16(4) | u16(6) << 16 : u16(4) << 16 | u16(6));
            if (directory + 2 > size) return 1;
            const int entries = u16(directory);
            for (int i = 0; i < entries; ++i) {
                const size_t entry = directory + 2 + 12u * static_cast<size_t>(i);
                if (entry + 12 > size) break;
                if (u16(entry) == 0x0112) {
                    const int value = u16(entry + 8);
                    return value >= 1 && value <= 8 ? value : 1;
                }
            }
            return 1;
        }
        if (std::fseek(file, next, SEEK_SET) != 0) return 1;
    }
    return 1;
}

// Rewrites `image` upright. Orientations 5..8 swap width and height.
bool applyOrientation(GreyImage& image, int orientation, std::string& error) {
    if (orientation <= 1) return true;
    const int w = image.width;
    const int h = image.height;
    const bool turned = orientation >= 5;
    const int outW = turned ? h : w;
    const int outH = turned ? w : h;
    uint8_t* turnedPixels = static_cast<uint8_t*>(std::malloc(static_cast<size_t>(w) * h));
    if (!turnedPixels) {
        error = "out of memory";
        return false;
    }
    const uint8_t* src = image.pixels.get();
    for (int y = 0; y < outH; ++y) {
        for (int x = 0; x < outW; ++x) {
            int sx = x;
            int sy = y;
            switch (orientation) {
                case 2: sx = w - 1 - x; break;
                case 3: sx = w - 1 - x; sy = h - 1 - y; break;
                case 4: sy = h - 1 - y; break;
                case 5: sx = y; sy = x; break;
                case 6: sx = y; sy = h - 1 - x; break;
                case 7: sx = w - 1 - y; sy = h - 1 - x; break;
                default: sx = w - 1 - y; sy = x; break;  // 8
            }
            turnedPixels[static_cast<size_t>(y) * outW + x] = src[static_cast<size_t>(sy) * w + sx];
        }
    }
    image.pixels.reset(turnedPixels);
    image.width = outW;
    image.height = outH;
    return true;
}

// ---- Baseline JPEG through TJpgDec -------------------------------------------------

struct JpegSession {
    FILE* file;
    uint8_t* pixels;  // crop.width * crop.height
    Crop crop;        // in the scaled image's coordinates
    bool complete;
};

size_t jpegInput(JDEC* decoder, uint8_t* buffer, size_t count) {
    auto* session = static_cast<JpegSession*>(decoder->device);
    if (buffer) return std::fread(buffer, 1, count, session->file);
    return std::fseek(session->file, static_cast<long>(count), SEEK_CUR) == 0 ? count : 0;
}

// Receives one decoded block (already scaled, 8-bit grey) and keeps the part
// inside the crop, so memory is the crop and not the picture.
int jpegOutput(JDEC* decoder, void* bitmap, JRECT* rect) {
    auto* session = static_cast<JpegSession*>(decoder->device);
    const Crop& crop = session->crop;
    if (rect->top >= crop.top + crop.height) {
        // Blocks arrive top to bottom, so nothing further is needed: stop the decode.
        session->complete = true;
        return 0;
    }
    const int blockWidth = rect->right - rect->left + 1;
    const int x0 = std::max<int>(rect->left, crop.left);
    const int x1 = std::min<int>(rect->right + 1, crop.left + crop.width);
    const int y0 = std::max<int>(rect->top, crop.top);
    const int y1 = std::min<int>(rect->bottom + 1, crop.top + crop.height);
    if (x0 >= x1) return 1;
    const auto* src = static_cast<const uint8_t*>(bitmap);
    for (int y = y0; y < y1; ++y) {
        std::memcpy(session->pixels + static_cast<size_t>(y - crop.top) * crop.width + (x0 - crop.left),
                    src + static_cast<size_t>(y - rect->top) * blockWidth + (x0 - rect->left),
                    static_cast<size_t>(x1 - x0));
    }
    return 1;
}

enum class JpegResult { Done, Failed, NotBaseline };

JpegResult decodeBaselineJpeg(FILE* file, int needWidth, int needHeight, GreyImage& out, std::string& error) {
    // Tables, the 2 KB input buffer and one MCU; the library needs about 12 KB.
    constexpr size_t kPoolBytes = 16 * 1024;
    std::unique_ptr<void, FreeDeleter> pool(std::malloc(kPoolBytes));
    if (!pool) {
        error = "out of memory";
        return JpegResult::Failed;
    }
    JpegSession session{file, nullptr, {}, false};
    JDEC decoder;
    std::rewind(file);
    // Anything it will not take (progressive, arithmetic, CMYK, odd sampling) gets
    // a second chance with the whole-image decoder.
    if (jd_prepare(&decoder, jpegInput, pool.get(), kPoolBytes, &session) != JDR_OK) return JpegResult::NotBaseline;
    if (static_cast<uint64_t>(decoder.width) * decoder.height > kMaxPixels) {
        error = "picture too large";
        return JpegResult::Failed;
    }

    // The largest power-of-two reduction that still leaves the crop big enough.
    const Crop full = centreCrop(decoder.width, decoder.height, needWidth, needHeight);
    uint8_t scale = 0;
    while (scale < 3 && (full.width >> (scale + 1)) >= needWidth && (full.height >> (scale + 1)) >= needHeight) ++scale;
    const int scaledWidth = decoder.width >> scale;
    const int scaledHeight = decoder.height >> scale;
    if (scaledWidth == 0 || scaledHeight == 0) {
        error = "picture too small";
        return JpegResult::Failed;
    }
    session.crop = centreCrop(scaledWidth, scaledHeight, needWidth, needHeight);
    // Zeroed so a file that ends early shows black, not stale heap, in the missing part.
    out.pixels.reset(static_cast<uint8_t*>(std::calloc(static_cast<size_t>(session.crop.width), session.crop.height)));
    if (!out.pixels) {
        error = "out of memory";
        return JpegResult::Failed;
    }
    session.pixels = out.pixels.get();
    const JRESULT result = jd_decomp(&decoder, jpegOutput, scale);
    if (result != JDR_OK && !(result == JDR_INTR && session.complete)) {
        error = "damaged JPEG";
        return JpegResult::Failed;
    }
    out.width = session.crop.width;
    out.height = session.crop.height;
    return JpegResult::Done;
}

// ---- PNG and other JPEGs through stb_image -----------------------------------------

bool decodeWhole(FILE* file, bool jpeg, GreyImage& out, std::string& error) {
    std::fseek(file, 0, SEEK_END);
    const uint64_t fileBytes = static_cast<uint64_t>(std::max(std::ftell(file), 0L));
    std::rewind(file);
    int width = 0;
    int height = 0;
    int channels = 0;
    if (!stbi_info_from_file(file, &width, &height, &channels) || width <= 0 || height <= 0) {
        error = "not a JPEG or PNG picture";
        return false;
    }
    const uint64_t pixels = static_cast<uint64_t>(width) * height;
    // Peak allocation of stb_image, from measurements on the host. A progressive JPEG
    // keeps every coefficient besides its planes and the output: 5.3 bytes per pixel
    // for 4:2:0 colour. A PNG holds either the compressed stream with the inflated
    // rows, or the inflated rows with the unfiltered image, whichever is larger.
    uint64_t need = 0;
    if (jpeg) {
        need = pixels * (channels >= 3 ? 6 : 4);
    } else {
        const uint64_t rowBytes = pixels * static_cast<uint64_t>(channels) * (stbi_is_16_bit_from_file(file) ? 2 : 1);
        need = std::max(fileBytes + rowBytes, 2 * rowBytes);
    }
    if (pixels > kMaxPixels || need > kWholeImageBudgetBytes) {
        error = "picture too large";
        return false;
    }
    std::rewind(file);
    out.pixels.reset(stbi_load_from_file(file, &width, &height, &channels, 1));
    if (!out.pixels) {
        error = stbi_failure_reason() ? stbi_failure_reason() : "decode failed";
        return false;
    }
    out.width = width;
    out.height = height;
    return true;
}

}  // namespace

bool decodeGrey(const std::string& path, int minWidth, int minHeight, GreyImage& out, std::string& error) {
    File file{path};
    if (!file.handle) {
        error = "cannot open file";
        return false;
    }
    if (minWidth <= 0 || minHeight <= 0) {
        error = "bad size";
        return false;
    }
    uint8_t magic[2] = {};
    const bool jpeg = std::fread(magic, 1, 2, file.handle) == 2 && magic[0] == 0xFF && magic[1] == 0xD8;
    const int orientation = jpeg ? exifOrientation(file.handle) : 1;
    // The decoder sees the pixels as stored, so ask for the crop turned the same way.
    const bool turned = orientation >= 5;
    JpegResult result = JpegResult::NotBaseline;
    if (jpeg) {
        result = decodeBaselineJpeg(file.handle, turned ? minHeight : minWidth, turned ? minWidth : minHeight, out, error);
    }
    if (result == JpegResult::Failed) return false;
    if (result == JpegResult::NotBaseline && !decodeWhole(file.handle, jpeg, out, error)) return false;
    return applyOrientation(out, orientation, error);
}

}  // namespace svc::photos
