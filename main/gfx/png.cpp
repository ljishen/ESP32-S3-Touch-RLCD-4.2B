#include "gfx/png.h"

#include <algorithm>
#include <cstdio>

#include "core/crc32.h"

namespace gfx {

namespace {

void putU32(std::vector<uint8_t>& out, uint32_t v) {
    for (int shift = 24; shift >= 0; shift -= 8) out.push_back(static_cast<uint8_t>(v >> shift));
}

// Appends a chunk header and returns where its type begins, for closeChunk.
size_t openChunk(std::vector<uint8_t>& out, const char type[4], size_t length) {
    putU32(out, static_cast<uint32_t>(length));
    out.insert(out.end(), type, type + 4);
    return out.size() - 4;
}

void closeChunk(std::vector<uint8_t>& out, size_t typeAt) {
    putU32(out, core::crc32(out.data() + typeAt, out.size() - typeAt));
}

}  // namespace

std::vector<uint8_t> encodePng(const Bitmap& image) {
    constexpr size_t kMaxStored = 65535;
    size_t stride = static_cast<size_t>(image.stride());
    size_t rawSize = (stride + 1) * image.height;  // each row is led by a filter byte
    size_t blocks = std::max<size_t>(1, (rawSize + kMaxStored - 1) / kMaxStored);
    size_t zlibSize = 2 + blocks * 5 + rawSize + 4;

    std::vector<uint8_t> out;
    out.reserve(8 + 25 + 12 + zlibSize + 12);
    static constexpr uint8_t kSignature[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
    out.assign(kSignature, kSignature + 8);

    size_t chunk = openChunk(out, "IHDR", 13);
    putU32(out, image.width);
    putU32(out, image.height);
    out.insert(out.end(), {1, 0, 0, 0, 0});  // 1 bit, greyscale, deflate, no filter, no interlace
    closeChunk(out, chunk);

    chunk = openChunk(out, "IDAT", zlibSize);
    out.insert(out.end(), {0x78, 0x01});
    uint32_t adlerA = 1, adlerB = 0;
    size_t written = 0, blockLeft = 0;
    auto putRaw = [&](uint8_t byte) {
        if (blockLeft == 0) {
            blockLeft = std::min(kMaxStored, rawSize - written);
            bool final = written + blockLeft == rawSize;
            out.insert(out.end(), {static_cast<uint8_t>(final), static_cast<uint8_t>(blockLeft),
                                   static_cast<uint8_t>(blockLeft >> 8), static_cast<uint8_t>(~blockLeft),
                                   static_cast<uint8_t>(~blockLeft >> 8)});
        }
        out.push_back(byte);
        adlerA = (adlerA + byte) % 65521;
        adlerB = (adlerB + adlerA) % 65521;
        ++written;
        --blockLeft;
    };
    // PNG greyscale has 1 = white, and the bits past the width must not carry junk.
    uint8_t lastMask = static_cast<uint8_t>(0xFF << (stride * 8 - image.width));
    for (size_t y = 0; y < image.height; ++y) {
        putRaw(0);
        const uint8_t* row = image.data + y * stride;
        for (size_t i = 0; i < stride; ++i) {
            uint8_t white = static_cast<uint8_t>(~row[i]);
            putRaw(i + 1 == stride ? white & lastMask : white);
        }
    }
    if (rawSize == 0) out.insert(out.end(), {1, 0, 0, 0xFF, 0xFF});
    putU32(out, adlerB << 16 | adlerA);
    closeChunk(out, chunk);

    chunk = openChunk(out, "IEND", 0);
    closeChunk(out, chunk);
    return out;
}

bool writePng(const char* path, const Bitmap& image) {
    std::vector<uint8_t> png = encodePng(image);
    std::FILE* f = std::fopen(path, "wb");
    if (!f) return false;
    bool ok = std::fwrite(png.data(), 1, png.size(), f) == png.size();
    return std::fclose(f) == 0 && ok;
}

}  // namespace gfx
