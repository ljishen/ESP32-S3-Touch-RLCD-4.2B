#!/usr/bin/env python3
"""Converts the built-in pictures to 1-bit and writes main/gfx/assets/photos.{h,cpp}.

Requirements: Python 3.9+, Pillow >= 9, numpy >= 1.22.

    tools/gen_photos.py              # regenerate the assets and the preview PNGs
    tools/gen_photos.py --compare    # also write every dither for every picture, to choose

Sources are in assets/photos (see SOURCES.md there). Previews go to
build/host/specimens/photos. The output is deterministic, so regenerating without
changing the table below leaves the committed files untouched.
"""

import argparse
import sys
import zlib
from pathlib import Path

import numpy as np
from PIL import Image, ImageFilter

ROOT = Path(__file__).resolve().parent.parent
SRC_DIR = ROOT / "assets" / "photos"
OUT_DIR = ROOT / "main" / "gfx" / "assets"
PREVIEW_DIR = ROOT / "build" / "host" / "specimens" / "photos"

FULL = (400, 300)
THUMB = (100, 75)

# One row per picture, in library order.
#   focus   centre of the crop as fractions of the source (x, y)
#   zoom    crop width as a fraction of the widest 4:3 crop that fits
#   mix     R, G, B weights for the grey conversion. A print on cream paper reads
#           better through the channel in which its main pigment is darkest.
#   levels  percentiles mapped to black and white
#   gamma   applied to the stretched grey; above 1 darkens the mid-tones
#   contrast  strength of an S-curve around `pivot`; 0 leaves the tones alone
#   sharp   unsharp mask (radius px, percent) at the final size
#   dither  threshold | floyd | atkinson | stucki | blue
#   thumb   optional overrides of the above for the 100 x 75 thumbnail
PHOTOS = [
    dict(id="great_wave", file="great_wave.jpg",
         zh="神奈川冲浪里", en="The Great Wave off Kanagawa",
         by_zh="葛饰北斋，约 1831 年", by_en="Katsushika Hokusai, c. 1831",
         focus=(0.5, 0.5), zoom=1.0, mix=(0.7, 0.3, 0.0), levels=(2, 92), gamma=1.0,
         contrast=0.4, pivot=0.5, sharp=(1.0, 80), dither="atkinson"),
    dict(id="kanbara", file="kanbara.jpg",
         zh="蒲原 夜之雪", en="Evening Snow at Kanbara",
         by_zh="歌川广重，约 1833 年", by_en="Utagawa Hiroshige, c. 1833",
         focus=(0.5, 0.52), zoom=0.86, mix=(0.3, 0.4, 0.3), levels=(2, 94), gamma=1.0,
         contrast=0.4, pivot=0.5, sharp=(1.0, 80), dither="atkinson"),
    dict(id="sudden_shower", file="sudden_shower.jpg",
         zh="大桥安宅骤雨", en="Sudden Shower over Shin-Ohashi Bridge",
         by_zh="歌川广重，1857 年", by_en="Utagawa Hiroshige, 1857",
         focus=(0.5, 0.68), zoom=1.0, mix=(0.5, 0.4, 0.1), levels=(2, 94), gamma=1.0,
         contrast=0.3, pivot=0.5, sharp=(1.0, 80), dither="atkinson"),
    dict(id="koson_crow", file="koson_crow.jpg",
         zh="雪枝寒鸦", en="Cawing Crow",
         by_zh="小原古邨，约 1900 年代", by_en="Ohara Koson, c. 1900s",
         focus=(0.5, 0.4), zoom=1.0, mix=(0.3, 0.4, 0.3), levels=(2, 80), gamma=1.0,
         contrast=0.5, pivot=0.55, sharp=(1.0, 80), dither="atkinson"),
    dict(id="rhinoceros", file="rhinoceros.jpg",
         zh="犀牛", en="The Rhinoceros",
         by_zh="阿尔布雷希特·丢勒，1515 年", by_en="Albrecht Dürer, 1515",
         focus=(0.5, 0.7), zoom=0.95, mix=(0.3, 0.4, 0.3), levels=(2, 85), gamma=1.0,
         contrast=0.4, pivot=0.5, sharp=(1.0, 80), dither="atkinson"),
    dict(id="flammarion", file="flammarion.jpg",
         zh="弗拉马利翁版画", en="The Flammarion Engraving",
         by_zh="佚名，1888 年", by_en="Unknown engraver, 1888",
         focus=(0.5, 0.5), zoom=1.0, mix=(0.3, 0.4, 0.3), levels=(2, 98), gamma=1.0,
         contrast=0.0, pivot=0.5, sharp=(1.0, 80), dither="threshold",
         thumb=dict(dither="atkinson")),
    dict(id="medusae", file="medusae.jpg",
         zh="盘水母", en="Discomedusae",
         by_zh="恩斯特·海克尔，1904 年", by_en="Ernst Haeckel, 1904",
         focus=(0.5, 0.27), zoom=1.0, mix=(0.3, 0.4, 0.3), levels=(2, 90), gamma=1.0,
         contrast=0.3, pivot=0.5, sharp=(1.0, 80), dither="atkinson"),
    dict(id="earthrise", file="earthrise.jpg",
         zh="地出", en="Earthrise",
         by_zh="NASA / 威廉·安德斯，1968 年", by_en="NASA / Bill Anders, 1968",
         focus=(0.5, 0.6), zoom=0.7, mix=(0.3, 0.4, 0.3), levels=(0.5, 99.95), gamma=1.25,
         contrast=0.0, pivot=0.5, sharp=(1.0, 80), dither="atkinson"),
]

# ---------------------------------------------------------------- tone mapping


def load_grey(path, mix):
    rgb = np.asarray(Image.open(path).convert("RGB"), dtype=np.float32) / 255.0
    weights = np.array(mix, dtype=np.float32)
    return rgb @ (weights / weights.sum())


def crop_box(width, height, focus, zoom):
    """The 4:3 box of the requested zoom, pushed inside the source where the focus is near an edge."""
    crop_w = min(width, height * 4 / 3) * zoom
    crop_h = crop_w * 3 / 4
    left = min(max(focus[0] * width - crop_w / 2, 0), width - crop_w)
    top = min(max(focus[1] * height - crop_h / 2, 0), height - crop_h)
    return (left, top, left + crop_w, top + crop_h)


def render_grey(spec, size):
    """Source -> cropped, resized, tone-mapped float image in 0..1 (0 = black)."""
    grey = load_grey(SRC_DIR / spec["file"], spec["mix"])
    image = Image.fromarray(grey, mode="F")
    box = crop_box(image.width, image.height, spec["focus"], spec["zoom"])
    image = image.resize(size, Image.Resampling.LANCZOS, box=box)
    grey = np.clip(np.asarray(image, dtype=np.float32), 0, 1)

    lo, hi = np.percentile(grey, spec["levels"])
    grey = np.clip((grey - lo) / max(hi - lo, 1e-6), 0, 1)
    grey = grey ** spec["gamma"]
    if spec["contrast"] > 0:
        # A logistic curve renormalised so black stays black and white stays white.
        k, pivot = spec["contrast"] * 10, spec["pivot"]
        curve = lambda v: 1 / (1 + np.exp(-k * (v - pivot)))
        grey = (curve(grey) - curve(0.0)) / (curve(1.0) - curve(0.0))
    radius, percent = spec["sharp"]
    if percent > 0:
        image = Image.fromarray((grey * 255).astype(np.uint8), mode="L")
        image = image.filter(ImageFilter.UnsharpMask(radius=radius, percent=percent, threshold=0))
        grey = np.asarray(image, dtype=np.float32) / 255.0
    return grey


# -------------------------------------------------------------------- dithers

# Error-diffusion kernels: (dx, dy, weight) with the divisor. Atkinson spreads only
# 6/8 of the error, which keeps highlights and shadows clean.
KERNELS = {
    "floyd": (16, [(1, 0, 7), (-1, 1, 3), (0, 1, 5), (1, 1, 1)]),
    "atkinson": (8, [(1, 0, 1), (2, 0, 1), (-1, 1, 1), (0, 1, 1), (1, 1, 1), (0, 2, 1)]),
    "stucki": (42, [(1, 0, 8), (2, 0, 4), (-2, 1, 2), (-1, 1, 4), (0, 1, 8), (1, 1, 4), (2, 1, 2),
                    (-2, 2, 1), (-1, 2, 2), (0, 2, 4), (1, 2, 2), (2, 2, 1)]),
}


def diffuse(grey, name):
    """Serpentine error diffusion. Returns a bool array, True = ink."""
    divisor, taps = KERNELS[name]
    height, width = grey.shape
    work = np.zeros((height + 2, width + 4), dtype=np.float64)
    work[:height, 2:width + 2] = grey
    ink = np.zeros((height, width), dtype=bool)
    for y in range(height):
        forward = y % 2 == 0
        columns = range(width) if forward else range(width - 1, -1, -1)
        row = work[y]
        for x in columns:
            value = row[x + 2]
            white = value >= 0.5
            ink[y, x] = not white
            error = (value - (1.0 if white else 0.0)) / divisor
            if error:
                for dx, dy, weight in taps:
                    work[y + dy, x + 2 + (dx if forward else -dx)] += error * weight
    return ink


def blue_noise_mask(size=64, seed=7):
    """A void-and-cluster threshold mask with values in (0, 1)."""
    rng = np.random.default_rng(seed)
    yy, xx = np.meshgrid(np.arange(size), np.arange(size), indexing="ij")
    dy, dx = np.minimum(yy, size - yy), np.minimum(xx, size - xx)
    kernel = np.exp(-(dx * dx + dy * dy) / (2 * 1.9 ** 2))

    def stamp(energy, y, x, sign):
        energy += sign * np.roll(np.roll(kernel, y, axis=0), x, axis=1)

    points = np.zeros((size, size), dtype=bool)
    energy = np.zeros((size, size))
    count = size * size // 10
    for index in rng.choice(size * size, count, replace=False):
        points[index // size, index % size] = True
        stamp(energy, index // size, index % size, 1)
    # Even the seed pattern out: move the tightest cluster into the largest void.
    while True:
        cluster = np.unravel_index(np.argmax(np.where(points, energy, -np.inf)), points.shape)
        points[cluster] = False
        stamp(energy, cluster[0], cluster[1], -1)
        void = np.unravel_index(np.argmin(np.where(points, np.inf, energy)), points.shape)
        points[void] = True
        stamp(energy, void[0], void[1], 1)
        if void == cluster:
            break
    rank = np.zeros((size, size), dtype=np.int32)
    # Ranks below the seed count: peel clusters off a copy of the pattern.
    peel, peel_energy = points.copy(), energy.copy()
    for value in range(count - 1, -1, -1):
        cluster = np.unravel_index(np.argmax(np.where(peel, peel_energy, -np.inf)), peel.shape)
        peel[cluster] = False
        stamp(peel_energy, cluster[0], cluster[1], -1)
        rank[cluster] = value
    # Ranks above it: keep filling the largest void.
    for value in range(count, size * size):
        void = np.unravel_index(np.argmin(np.where(points, np.inf, energy)), points.shape)
        points[void] = True
        stamp(energy, void[0], void[1], 1)
        rank[void] = value
    return (rank + 0.5) / (size * size)


_blue = None


def dither(grey, method):
    global _blue
    if method == "threshold":
        return grey < 0.5
    if method == "blue":
        if _blue is None:
            _blue = blue_noise_mask()
        height, width = grey.shape
        mask = np.tile(_blue, (height // 64 + 1, width // 64 + 1))[:height, :width]
        return grey < mask
    return diffuse(grey, method)


def pack_bits(ink):
    """Bitmap layout: rows padded to bytes, MSB = leftmost, 1 = ink."""
    return np.packbits(ink, axis=1).tobytes()


# ---------------------------------------------------------------- compression
#
# LZ77 in the LZ4 block layout, which the device unpacks in about twenty lines:
#   token      high nibble = literal count, low nibble = match length - 4
#   [count+]   while the nibble is 15, further bytes add to it (255 = continue)
#   literals
#   offset     two bytes, little endian, 1..65535 back from the write position
#   [length+]
# The last sequence is literals only. PackBits run-length coding is measured as well
# and printed next to it: it comes out 2 to 15 % larger, because dithered rows have
# few byte runs while a match against the row above (distance 50) still catches the
# vertical structure a dither leaves.

MIN_MATCH = 4
MAX_MATCH = 2048  # bounds the compressor's work on long flat areas; the format has no limit


def lz_compress(data):
    size = len(data)
    # Longest match at every position, by walking earlier positions with the same
    # 4-byte prefix. The inputs are 15 KB, so the quadratic worst case does not matter.
    heads = {}
    best_len = [0] * size
    best_off = [0] * size
    for pos in range(size - MIN_MATCH + 1):
        key = data[pos:pos + MIN_MATCH]
        chain = heads.setdefault(key, [])
        longest, offset = 0, 0
        for candidate in reversed(chain[-64:]):
            length = MIN_MATCH
            limit = min(size - pos, MAX_MATCH)
            while length < limit and data[candidate + length] == data[pos + length]:
                length += 1
            if length > longest:
                longest, offset = length, pos - candidate
        best_len[pos], best_off[pos] = longest, offset
        chain.append(pos)

    def extra(count):
        return 0 if count < 15 else 1 + (count - 15) // 255

    # Optimal parse, right to left, over two states per position:
    #   fresh[i]  bytes for data[i:] when a new sequence (token) starts at i
    #   inrun[i]  the same when i continues the literal run of an open sequence
    # The extra length bytes of long literal runs are left out of the estimate.
    INF = 1 << 30
    fresh = [INF] * (size + 1)
    inrun = [INF] * (size + 1)
    step = [None] * (size + 1)  # match length chosen in the literal state, 0 = literal
    inrun[size] = 0
    fresh[size] = 0
    for pos in range(size - 1, -1, -1):
        best, pick = 1 + inrun[pos + 1], 0
        longest = best_len[pos]
        if longest >= MIN_MATCH:
            # Every short length, then a few long ones: trying all of a 10 KB run is quadratic.
            for length in [*range(MIN_MATCH, min(longest, 48)), *{longest, longest * 3 // 4, longest // 2}]:
                if length < MIN_MATCH:
                    continue
                total = 2 + extra(length - MIN_MATCH) + fresh[pos + length]
                if total < best:
                    best, pick = total, length
        inrun[pos], step[pos] = best, pick
        fresh[pos] = 1 + best
    choice = {}
    pos = 0
    while pos < size:
        start = pos
        while pos < size and step[pos] == 0:
            pos += 1
        length = step[pos] if pos < size else 0
        choice[start] = (pos - start, length, best_off[pos] if length else 0)
        pos += length

    out = bytearray()

    def put_extra(count):
        if count >= 15:
            count -= 15
            while count >= 255:
                out.append(255)
                count -= 255
            out.append(count)

    pos = 0
    while pos < size:
        lit, length, offset = choice[pos]
        out.append((min(lit, 15) << 4) | (min(length - MIN_MATCH, 15) if length else 0))
        put_extra(lit)
        out += data[pos:pos + lit]
        pos += lit
        if length:
            out += bytes((offset & 255, offset >> 8))
            put_extra(length - MIN_MATCH)
            pos += length
    assert lz_decompress(bytes(out), size) == data
    return bytes(out)


def lz_decompress(packed, size):
    out = bytearray()
    pos = 0

    def more(count):
        nonlocal pos
        if count == 15:
            while True:
                byte = packed[pos]
                pos += 1
                count += byte
                if byte != 255:
                    break
        return count

    while pos < len(packed):
        token = packed[pos]
        pos += 1
        lit = more(token >> 4)
        out += packed[pos:pos + lit]
        pos += lit
        if pos >= len(packed):
            break
        offset = packed[pos] | packed[pos + 1] << 8
        pos += 2
        for _ in range(more(token & 15) + MIN_MATCH):
            out.append(out[-offset])
    assert len(out) == size
    return bytes(out)


def packbits_size(data):
    """Size PackBits would give, for the comparison printed at the end."""
    total, pos, size = 0, 0, len(data)
    literals = 0
    while pos < size:
        run = 1
        while pos + run < size and run < 128 and data[pos + run] == data[pos]:
            run += 1
        if run >= 3:
            total += 2 + (literals + (literals + 127) // 128 if literals else 0)
            literals = 0
        else:
            literals += run
        pos += run
    return total + (literals + (literals + 127) // 128 if literals else 0)


# --------------------------------------------------------------------- output


def save_png(ink, path, scale=1):
    image = Image.fromarray(np.where(ink, 0, 255).astype(np.uint8), mode="L")
    if scale != 1:
        image = image.resize((image.width * scale, image.height * scale), Image.Resampling.NEAREST)
    image.save(path)


def c_bytes(data):
    lines = []
    for start in range(0, len(data), 20):
        lines.append("    " + ",".join(str(b) for b in data[start:start + 20]) + ",")
    return "\n".join(lines)


HEADER = """\
// Generated by tools/gen_photos.py from assets/photos. Do not edit.
// The built-in pictures: 1-bit, Bitmap layout (rows padded to bytes, MSB = leftmost,
// 1 = ink), stored LZ-compressed.
#pragma once

#include <cstddef>
#include <cstdint>

namespace gfx::assets {

inline constexpr int kPhotoWidth = %d;
inline constexpr int kPhotoHeight = %d;
inline constexpr int kPhotoThumbWidth = %d;
inline constexpr int kPhotoThumbHeight = %d;

struct PackedImage {
    const uint8_t* data;
    uint32_t size;      // compressed bytes
    uint32_t rawSize;   // bytes after unpacking
    uint32_t crc32;     // of the unpacked bytes (IEEE 802.3, as zlib)
};

struct Photo {
    const char* id;
    const char* titleZh;
    const char* titleEn;
    const char* creditZh;
    const char* creditEn;
    PackedImage full;
    PackedImage thumb;
};

extern const Photo kPhotos[];
extern const int kPhotoCount;

// Unpacks into `out`, which must hold image.rawSize bytes. Returns false, leaving
// `out` partly written, if the data does not decode to exactly that size.
bool unpackPhoto(const PackedImage& image, uint8_t* out, size_t outSize);

uint32_t photoCrc32(const uint8_t* data, size_t size);

}  // namespace gfx::assets
"""

DECODER = """\
// LZ77 in the LZ4 block layout: a token holds the literal count (high nibble) and
// match length - 4 (low nibble), 15 meaning "more bytes follow"; then the literals,
// then a 16-bit little-endian distance back from the write position. The format is
// documented with the compressor in tools/gen_photos.py. Every read and write is
// bounds-checked so a corrupt table cannot write outside `out`.
bool unpackPhoto(const PackedImage& image, uint8_t* out, size_t outSize) {
    if (outSize != image.rawSize) return false;
    const uint8_t* in = image.data;
    const uint8_t* const inEnd = in + image.size;
    size_t written = 0;
    auto extended = [&](size_t count) {
        if (count == 15) {
            uint8_t more = 255;
            while (more == 255 && in < inEnd) count += more = *in++;
        }
        return count;
    };
    while (in < inEnd) {
        const uint8_t token = *in++;
        const size_t literals = extended(token >> 4);
        if (literals > static_cast<size_t>(inEnd - in) || literals > outSize - written) return false;
        for (size_t i = 0; i < literals; ++i) out[written++] = *in++;
        if (in == inEnd) break;
        if (inEnd - in < 2) return false;
        const size_t distance = in[0] | in[1] << 8;
        in += 2;
        const size_t length = extended(token & 15) + 4;
        if (distance == 0 || distance > written || length > outSize - written) return false;
        // Byte by byte on purpose: a match may overlap the bytes it is producing.
        for (size_t i = 0; i < length; ++i, ++written) out[written] = out[written - distance];
    }
    return written == outSize;
}

uint32_t photoCrc32(const uint8_t* data, size_t size) {
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < size; ++i) {
        crc ^= data[i];
        for (int bit = 0; bit < 8; ++bit) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}
"""


def c_string(text):
    return '"' + text.replace("\\", "\\\\").replace('"', '\\"') + '"'


def write_if_changed(path, text):
    if not path.exists() or path.read_text(encoding="utf-8") != text:
        path.write_text(text, encoding="utf-8")


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--compare", action="store_true",
                        help="write every dither of every picture to the preview directory")
    parser.add_argument("--only", help="comma-separated ids to process (previews only, no C++)")
    args = parser.parse_args()
    PREVIEW_DIR.mkdir(parents=True, exist_ok=True)
    only = set(args.only.split(",")) if args.only else None

    arrays, rows, report = [], [], []
    for spec in PHOTOS:
        if only and spec["id"] not in only:
            continue
        grey = render_grey(spec, FULL)
        if args.compare:
            compare = PREVIEW_DIR / "compare"
            compare.mkdir(exist_ok=True)
            Image.fromarray((grey * 255).astype(np.uint8), mode="L").save(compare / f"{spec['id']}_grey.png")
            for method in ("threshold", "floyd", "atkinson", "stucki", "blue"):
                ink = dither(grey, method)
                save_png(ink, compare / f"{spec['id']}_{method}.png")
                print(f"  {spec['id']:14s} {method:10s} {len(lz_compress(pack_bits(ink))):6d} bytes")
        full = dither(grey, spec["dither"])
        # At a quarter of the size, fine texture turns to noise: sharpen less and push
        # the tones apart so the thumbnail keeps its shapes.
        thumb_spec = {**spec, "sharp": (0.6, 40), "contrast": max(spec["contrast"], 0.5),
                      **spec.get("thumb", {})}
        thumb = dither(render_grey(thumb_spec, THUMB), thumb_spec["dither"])
        save_png(full, PREVIEW_DIR / f"{spec['id']}.png")
        save_png(thumb, PREVIEW_DIR / f"{spec['id']}_thumb.png")

        packed = []
        for ink in (full, thumb):
            raw = pack_bits(ink)
            data = lz_compress(raw)
            if len(data) >= len(raw):
                # Stored: one literal run in the same format, so the device has one path.
                data = lz_compress_stored(raw)
            packed.append((raw, data))
        name = "".join(part.capitalize() for part in spec["id"].split("_"))
        for suffix, (raw, data) in zip(("Full", "Thumb"), packed):
            arrays.append(f"const uint8_t k{name}{suffix}[] = {{\n{c_bytes(data)}\n}};")
        fields = ", ".join(
            f"{{k{name}{suffix}, {len(data)}, {len(raw)}, 0x{zlib.crc32(raw):08X}u}}"
            for suffix, (raw, data) in zip(("Full", "Thumb"), packed))
        rows.append(f"    {{{c_string(spec['id'])}, {c_string(spec['zh'])}, {c_string(spec['en'])},\n"
                    f"     {c_string(spec['by_zh'])}, {c_string(spec['by_en'])},\n     {fields}}},")
        report.append((spec["id"], spec["dither"], len(packed[0][1]), packbits_size(packed[0][0]),
                       len(packed[1][1]), float(full.mean())))

    print(f"{'id':16s}{'dither':10s}{'full LZ':>8s}{'PackBits':>9s}{'thumb':>7s}{'ink %':>7s}")
    for name, method, full_size, rle_size, thumb_size, ink in report:
        print(f"{name:16s}{method:10s}{full_size:8d}{rle_size:9d}{thumb_size:7d}{ink * 100:7.1f}")
    total_full = sum(r[2] for r in report)
    total = total_full + sum(r[4] for r in report)
    if report:
        print(f"average full {total_full / len(report):.0f} bytes, total with thumbnails {total} bytes")

    sheet = Image.new("L", (FULL[0] * 2 + 30, (FULL[1] + 10) * ((len(report) + 1) // 2) + 10), 160)
    for index, row in enumerate(report):
        sheet.paste(Image.open(PREVIEW_DIR / f"{row[0]}.png"),
                    (10 + (index % 2) * (FULL[0] + 10), 10 + (index // 2) * (FULL[1] + 10)))
    sheet.save(PREVIEW_DIR / "contact_sheet.png")
    thumbs = Image.new("L", (10 + (THUMB[0] + 10) * max(len(report), 1), THUMB[1] + 20), 160)
    for index, row in enumerate(report):
        thumbs.paste(Image.open(PREVIEW_DIR / f"{row[0]}_thumb.png"), (10 + index * (THUMB[0] + 10), 10))
    thumbs.save(PREVIEW_DIR / "thumbnails.png")

    if only:
        return 0
    write_if_changed(OUT_DIR / "photos.h", HEADER % (FULL + THUMB))
    body = ("// Generated by tools/gen_photos.py from assets/photos. Do not edit.\n"
            '#include "gfx/assets/photos.h"\n\nnamespace gfx::assets {\n\nnamespace {\n\n'
            + "\n\n".join(arrays) + "\n\n}  // namespace\n\n"
            + "const Photo kPhotos[] = {\n" + "\n".join(rows) + "\n};\n"
            + f"const int kPhotoCount = {len(rows)};\n\n" + DECODER + "\n}  // namespace gfx::assets\n")
    write_if_changed(OUT_DIR / "photos.cpp", body)
    return 0


def lz_compress_stored(raw):
    out = bytearray([0xF0])
    count = len(raw) - 15
    while count >= 255:
        out.append(255)
        count -= 255
    out.append(count)
    out += raw
    assert lz_decompress(bytes(out), len(raw)) == raw
    return bytes(out)


if __name__ == "__main__":
    sys.exit(main())
