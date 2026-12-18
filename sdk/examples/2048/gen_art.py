#!/usr/bin/env python3
"""Draws the pictures of the example game 2048 as sprites: its digits, its
tiles, its board's corners, its two button glyphs and its Home Screen icon.

Reads   assets/fonts/InterDisplay-Bold.ttf, assets/icons/arrow_counterclockwise.svg
Writes  sdk/examples/2048/art.h, sdk/examples/2048/icon.pbm

    sdk/examples/2048/gen_art.py [--preview DIR]

The canvas's text stops at 20 px and a tile needs bigger digits, so the game
carries its own: Inter Display Bold at four cap heights, one for each length
of number a tile holds. The tiles are sprites because a sprite costs the
same whatever it shows: a tile drawn from fills and discs costs two to three
times as much, and a full board in motion could pass the frame's drawing
budget (RLCD_DRAW_NS_* in sdk/rlcd.h). Making the sprites in the app would
pass rlcd_build's instruction budget instead.

Rounded shapes follow the canvas's rlcd_disc: a pixel is inside a corner of
radius r when dx^2 + dy^2 <= r^2 from the corner circle's centre pixel, so
a tile drawn with fills and discs while it scales (main.c) is the same
shape as its sprite at full size.

Needs Pillow, and rsvg-convert on PATH for the restart arrow (the system's
icon). The output is committed, so tools/build_wasm.sh needs neither.
"""
import argparse
import os
import subprocess
import tempfile

from PIL import Image, ImageDraw, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(os.path.dirname(os.path.dirname(HERE)))
FONT = os.path.join(REPO, "assets", "fonts", "InterDisplay-Bold.ttf")
RESTART_SVG = os.path.join(REPO, "assets", "icons", "arrow_counterclockwise.svg")

# Cap heights in px: numbers of 1-2, 3, 4 and 5 or more digits on a tile.
CAPS = (26, 18, 14, 11)
CAP_EM = 0.727  # Inter's cap height
CHARS = "0123456789+"
TILE, TILE_R = 58, 8
OUTLINES = (1, 2, 3)  # the paper tiles' outlines: 2, 4 and 8
RING_INSET = 3        # the paper ring inside tiles from 128
HALO = 4              # the glow round tiles from 2048, px outside the tile
BOARD_R = 14
GLYPH = 22            # the button glyphs, px square


def threshold(image, level=120):
    """1-bit from 8-bit coverage; a little under half keeps thin joins."""
    return image.point(lambda v: 255 if v >= level else 0, mode="L")


def digit(ch, cap):
    """The glyph's ink, `cap` rows from the cap line to the baseline (Inter's
    round digits overshoot by under a pixel at these sizes and are cut)."""
    font = ImageFont.truetype(FONT, round(cap / CAP_EM))
    image = Image.new("L", (cap * 2, cap * 2), 0)
    ImageDraw.Draw(image).text((cap // 2, cap + cap // 2), ch, font=font, fill=255, anchor="ls")
    image = threshold(image).crop((0, cap // 2, cap * 2, cap + cap // 2))
    if ch == "+":  # centred on the digits' middle
        box = image.getbbox()
        plus = image.crop(box)
        image = Image.new("L", image.size, 0)
        image.paste(plus, (box[0], (cap - plus.height) // 2))
    left, _, right, _ = image.getbbox()
    return image.crop((left, 0, right, cap))


def inside(x, y, w, h, r):
    """Whether pixel (x, y) is in the w x h rounded rectangle at the origin."""
    if x < 0 or y < 0 or x >= w or y >= h:
        return False
    cx = r if x < r else (w - 1 - r if x > w - 1 - r else x)
    cy = r if y < r else (h - 1 - r if y > h - 1 - r else y)
    return (x - cx) ** 2 + (y - cy) ** 2 <= r * r


def shape(w, h, test):
    image = Image.new("L", (w, h), 0)
    px = image.load()
    for y in range(h):
        for x in range(w):
            if test(x, y):
                px[x, y] = 255
    return image


def outline(w, h, r, width, inset=0):
    """A band `width` px wide whose outer edge is `inset` px inside the shape."""
    def test(x, y):
        return (inside(x - inset, y - inset, w - 2 * inset, h - 2 * inset, r - inset)
                and not inside(x - inset - width, y - inset - width, w - 2 * (inset + width),
                               h - 2 * (inset + width), r - inset - width))
    return shape(w, h, test)


def tone(image, level):
    """Keeps the pixels a 4 x 4 Bayer tone of `level` sixteenths has (gfx's
    tone(): kBayer in main/gfx/raster.h), the pattern at the sprite's origin.
    The game draws these sprites at even coordinates, where the tones it uses
    (4 and 8, whose patterns repeat every 2 px) meet the screen's own."""
    bayer = ((0, 8, 2, 10), (12, 4, 14, 6), (3, 11, 1, 9), (15, 7, 13, 5))
    out = image.copy()
    px = out.load()
    for y in range(out.height):
        for x in range(out.width):
            if bayer[y & 3][x & 3] >= level:
                px[x, y] = 0
    return out


def restart_glyph():
    with tempfile.TemporaryDirectory() as tmp:
        png = os.path.join(tmp, "restart.png")
        subprocess.run(["rsvg-convert", "-w", str(GLYPH * 4), "-h", str(GLYPH * 4), "-o", png, RESTART_SVG],
                       check=True)
        image = Image.open(png).convert("RGBA").getchannel("A")
    # The icon's stroke is 1.4 px at this size: a lower level draws it 2 px, as undo's.
    return threshold(image.resize((GLYPH, GLYPH), Image.Resampling.BOX), 70)


def undo_glyph():
    """A U-turn arrow pointing left, in the stroke of the system's icons
    (Framework7 has none in assets/icons)."""
    s = 8
    image = Image.new("L", (GLYPH * s, GLYPH * s), 0)
    d = ImageDraw.Draw(image)
    w = round(1.9 * s)
    top, bottom, left, right = 6 * s, 18 * s, 4 * s, 19 * s
    r = (bottom - top) // 2

    def dot(x, y):
        d.ellipse((x - w // 2, y - w // 2, x + w // 2, y + w // 2), fill=255)

    d.line((left + 2 * s, top, right - r, top), fill=255, width=w)
    d.arc((right - 2 * r, top, right, bottom), -90, 90, fill=255, width=w)
    d.line((right - r, bottom, left + 4 * s, bottom), fill=255, width=w)
    dot(left + 4 * s, bottom)
    for end in ((left + 5 * s, top - 5 * s), (left + 5 * s, top + 5 * s)):
        d.line(((left, top), end), fill=255, width=w)
        dot(left, top)
        dot(*end)
    return threshold(image.resize((GLYPH, GLYPH), Image.Resampling.BOX))


def icon():
    """30 x 30: four tiles with 2 0 4 8 cut out of them (Home draws the 1 bits
    in paper on an ink squircle)."""
    s = 8
    image = Image.new("L", (30 * s, 30 * s), 0)
    d = ImageDraw.Draw(image)
    font = ImageFont.truetype(FONT, round(8 / CAP_EM * s))
    for i, ch in enumerate("2048"):
        x, y = (i % 2) * 16 * s, (i // 2) * 16 * s
        d.rounded_rectangle((x, y, x + 14 * s - 1, y + 14 * s - 1), radius=3 * s, fill=255)
        d.text((x + 7 * s, y + 11 * s), ch, font=font, fill=0, anchor="ms")
    return threshold(image.resize((30, 30), Image.Resampling.BOX), 128)


def rows(image):
    """PBM raster: rows of (w + 7) / 8 bytes, the leftmost pixel in the top bit."""
    w, h = image.size
    px = image.load()
    out = bytearray()
    for y in range(h):
        for x0 in range(0, w, 8):
            byte = 0
            for x in range(x0, min(x0 + 8, w)):
                if px[x, y]:
                    byte |= 0x80 >> (x - x0)
            out.append(byte)
    return bytes(out)


def c_bytes(data, indent="    "):
    return "\n".join(indent + ", ".join(f"0x{b:02x}" for b in data[i:i + 16]) + ","
                     for i in range(0, len(data), 16))


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--preview", help="also write each picture as a PNG, 4x, into this directory")
    args = parser.parse_args()

    bits = bytearray()
    widths, offsets = [], []
    previews = {}
    for cap in CAPS:
        widths.append([])
        offsets.append([])
        for ch in CHARS:
            image = digit(ch, cap)
            widths[-1].append(image.width)
            offsets[-1].append(len(bits))
            bits += rows(image)
            previews[f"cap{cap}_{'plus' if ch == '+' else ch}"] = image

    tile = shape(TILE, TILE, lambda x, y: inside(x, y, TILE, TILE, TILE_R))
    halo_size = TILE + 2 * HALO
    halo_r = TILE_R + HALO
    halo = tone(shape(halo_size, halo_size, lambda x, y: inside(x, y, halo_size, halo_size, halo_r)
                      and not inside(x - HALO, y - HALO, TILE, TILE, TILE_R)), 4)
    board_corner = outline(2 * BOARD_R + 2, 2 * BOARD_R + 2, BOARD_R, 1)
    q = BOARD_R
    sprites = [  # (name, picture): the order is main.c's SPRITE_* after the digits
        ("TILE", tile),
        *((f"OUTLINE{w}", outline(TILE, TILE, TILE_R, w)) for w in OUTLINES),
        ("RING", outline(TILE, TILE, TILE_R, 1, RING_INSET)),
        ("HALO", halo),
        ("CELL", tone(tile, 4)),
        ("RESTART", restart_glyph()),
        ("UNDO", undo_glyph()),
        ("UNDO_DIM", tone(undo_glyph(), 8)),
        # the board outline's corners, each BOARD_R px square
        ("CORNER_TL", board_corner.crop((0, 0, q, q))),
        ("CORNER_TR", board_corner.crop((q + 2, 0, 2 * q + 2, q))),
        ("CORNER_BL", board_corner.crop((0, q + 2, q, 2 * q + 2))),
        ("CORNER_BR", board_corner.crop((q + 2, q + 2, 2 * q + 2, 2 * q + 2))),
    ]
    previews.update((name.lower(), image) for name, image in sprites)
    previews["icon"] = icon()

    out = [
        "/* Generated by sdk/examples/2048/gen_art.py from Inter Display Bold (assets/fonts, OFL)\n"
        " * and arrow_counterclockwise (assets/icons, MIT): do not edit. */",
        "#ifndef G2048_ART_H\n#define G2048_ART_H\n",
        f"#define TILE {TILE}\n#define TILE_R {TILE_R}\n#define RING_INSET {RING_INSET}\n"
        f"#define HALO {HALO}\n#define BOARD_R {BOARD_R}\n#define BUTTON_GLYPH {GLYPH}\n",
        f"#define GLYPH_SETS {len(CAPS)}",
        f"#define GLYPH_CHARS {len(CHARS)} /* 0-9, then '+' */\n",
        "/* Each set's cap height, which is its glyphs' height. */",
        "static const unsigned char glyph_cap[GLYPH_SETS] = {" + ", ".join(map(str, CAPS)) + "};\n",
        "/* Each glyph's width and where its rows start in glyph_bits. */",
        "static const unsigned char glyph_width[GLYPH_SETS][GLYPH_CHARS] = {",
        *("    {" + ", ".join(map(str, w)) + "}," for w in widths),
        "};",
        "static const unsigned short glyph_offset[GLYPH_SETS][GLYPH_CHARS] = {",
        *("    {" + ", ".join(map(str, o)) + "}," for o in offsets),
        "};",
        f"static const unsigned char glyph_bits[{len(bits)}] = {{\n{c_bytes(bits)}\n}};\n",
        "/* The other sprites, in the order of art[]. */",
        "enum {",
        *(f"    ART_{name}," for name, _ in sprites),
        "    ART_COUNT",
        "};",
    ]
    blob = bytearray()
    table = []
    for name, image in sprites:
        table.append(f"    {{{image.width}, {image.height}, {len(blob)}}}, /* {name} */")
        blob += rows(image)
    out += [
        "static const struct { unsigned char w, h; unsigned short offset; } art[ART_COUNT] = {",
        *table,
        "};",
        f"static const unsigned char art_bits[{len(blob)}] = {{\n{c_bytes(blob)}\n}};",
        "\n#endif",
    ]
    with open(os.path.join(HERE, "art.h"), "w") as f:
        f.write("\n".join(out) + "\n")
    with open(os.path.join(HERE, "icon.pbm"), "wb") as f:
        f.write(b"P4\n30 30\n" + rows(previews["icon"]))

    if args.preview:
        os.makedirs(args.preview, exist_ok=True)
        for name, image in previews.items():
            big = image.resize((image.width * 4, image.height * 4), Image.Resampling.NEAREST)
            Image.eval(big, lambda v: 255 - v).save(os.path.join(args.preview, name + ".png"))
    print(f"gen_art: {len(bits)} bytes of glyphs, {len(blob)} of sprites; art.h and icon.pbm written")


if __name__ == "__main__":
    main()
