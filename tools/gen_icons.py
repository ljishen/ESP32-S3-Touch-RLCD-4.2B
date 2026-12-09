#!/usr/bin/env python3
"""Rasterises Framework7 Icons to 1-bit gfx::Bitmap tables.

Reads   assets/icons.txt        lines: f7_name size [alias] [keep=N,N]
        assets/icons/<f7_name>.svg
Writes  main/gfx/icons.h and main/gfx/assets/icons.cpp

    tools/gen_icons.py                      regenerate
    tools/gen_icons.py --check              exit 1 if the generated files are stale
    tools/gen_icons.py --specimens build/host/specimens
    tools/gen_icons.py --import-from DIR    first copy SVGs that icons.txt names and
                                            assets/icons lacks from a Framework7 svg/ directory

The symbol is the alias, or <f7_name>_<size>. `keep=` draws only the listed sub-paths
(1-based, in file order) of a single-path icon: that is how the Wi-Fi strength steps are made.
Needs rsvg-convert (Ubuntu: librsvg2-bin).
"""

from __future__ import annotations

import argparse
import io
import re
import shutil
import subprocess
import sys
from dataclasses import dataclass
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFont

REPO = Path(__file__).resolve().parent.parent
LIST = REPO / "assets" / "icons.txt"
SVG_DIR = REPO / "assets" / "icons"
OUT_CPP = REPO / "main" / "gfx" / "assets" / "icons.cpp"
OUT_H = REPO / "main" / "gfx" / "icons.h"

# Each icon is drawn SCALE times too large, then every output pixel takes the mean coverage
# of its SCALE x SCALE block. A pixel is ink at THRESHOLD coverage. The threshold is below
# one half because the thinnest strokes are 1.1 to 1.4 px wide at 16 to 20 px: at one half
# a stroke that straddles two pixel columns would vanish, at 0.4 it keeps one of them.
SCALE = 16
THRESHOLD = 0.40
# The drawing may be shifted by these fractions of a pixel, the same in x and y choices; the
# shift whose coverage is closest to pure ink and paper wins, so strokes land on the grid.
PHASES = (0.0, -0.25, 0.25, -0.5, 0.5)
# Coverage gain a shifted drawing needs over the unshifted one, so symmetric icons stay put.
PHASE_BIAS = 0.004


@dataclass(frozen=True)
class Icon:
    source: str
    size: int
    symbol: str
    keep: tuple[int, ...] = ()


def read_list() -> list[Icon]:
    icons, seen = [], set()
    for number, line in enumerate(LIST.read_text(encoding="utf-8").splitlines(), 1):
        fields = line.split("#")[0].split()
        if not fields:
            continue
        if len(fields) < 2 or not fields[1].isdigit():
            sys.exit(f"gen_icons: {LIST.name}:{number}: expected 'f7_name size [alias] [keep=N,N]'")
        source, size = fields[0], int(fields[1])
        symbol, keep = f"{source}_{size}", ()
        for extra in fields[2:]:
            if extra.startswith("keep="):
                keep = tuple(int(n) for n in extra[5:].split(","))
            else:
                symbol = extra
        if not re.fullmatch(r"[a-z][a-z0-9_]*", symbol):
            sys.exit(f"gen_icons: {LIST.name}:{number}: '{symbol}' is not a valid symbol")
        if symbol in seen:
            sys.exit(f"gen_icons: {LIST.name}:{number}: '{symbol}' is listed twice")
        seen.add(symbol)
        icons.append(Icon(source, size, symbol, keep))
    return icons


_SUBPATH = re.compile(r"M[^M]*")


def _svg(icon: Icon) -> bytes:
    path = SVG_DIR / f"{icon.source}.svg"
    if not path.is_file():
        sys.exit(f"gen_icons: {path} is missing (see --import-from)")
    text = path.read_text(encoding="utf-8")
    if icon.keep:
        match = re.search(r'd="([^"]*)"', text)
        parts = _SUBPATH.findall(match.group(1)) if match else []
        if text.count("<path") != 1 or max(icon.keep) > len(parts):
            sys.exit(f"gen_icons: keep= does not fit {path.name} ({len(parts)} sub-paths)")
        kept = " ".join(parts[n - 1].strip() for n in icon.keep)
        text = text[:match.start(1)] + kept + text[match.end(1):]
    return text.encode("utf-8")


def _coverage(icon: Icon) -> np.ndarray:
    """Alpha of the icon at SCALE times its size, as floats 0..1."""
    side = icon.size * SCALE
    png = subprocess.run(
        ["rsvg-convert", "-w", str(side), "-h", str(side), "-f", "png"],
        input=_svg(icon), stdout=subprocess.PIPE, check=True).stdout
    image = Image.open(io.BytesIO(png)).convert("RGBA")
    return np.asarray(image, dtype=np.float32)[:, :, 3] / 255.0


def _downsample(hi: np.ndarray, size: int, dx: int, dy: int) -> np.ndarray:
    shifted = np.zeros_like(hi)
    h, w = hi.shape
    ys, yd = (slice(0, h - dy), slice(dy, h)) if dy >= 0 else (slice(-dy, h), slice(0, h + dy))
    xs, xd = (slice(0, w - dx), slice(dx, w)) if dx >= 0 else (slice(-dx, w), slice(0, w + dx))
    shifted[yd, xd] = hi[ys, xs]
    return shifted.reshape(size, SCALE, size, SCALE).mean(axis=(1, 3))


def rasterise(icon: Icon) -> np.ndarray:
    hi = _coverage(icon)
    best, best_score = None, -1.0
    for py in PHASES:
        for px in PHASES:
            cov = _downsample(hi, icon.size, round(px * SCALE), round(py * SCALE))
            score = float(np.abs(cov - 0.5).mean()) - PHASE_BIAS * ((px != 0) + (py != 0))
            if score > best_score + 1e-9:
                best, best_score = cov, score
    return best >= THRESHOLD


def build_all() -> list[tuple[str, np.ndarray]]:
    return [(icon.symbol, rasterise(icon)) for icon in read_list()]


# ---------------------------------------------------------------------------------------

HEADER = "// Generated by tools/gen_icons.py from assets/icons.txt. Do not edit.\n"


def _wrap(items: list[str], indent: str = "    ", width: int = 100) -> str:
    lines, line = [], indent
    for item in items:
        if len(line) + len(item) > width and line != indent:
            lines.append(line.rstrip())
            line = indent
        line += item
    if line != indent:
        lines.append(line.rstrip())
    return "\n".join(lines)


def emit(icons: list[Icon], bitmaps: list[np.ndarray]) -> dict[Path, str]:
    names = [i.symbol for i in icons]
    decls = _wrap([f"{n}, " for n in names], indent="    ").rstrip().rstrip(",")
    header = (
        HEADER
        + "// 1-bit icons rasterised from Framework7 Icons (MIT). Each is a square of the size in\n"
        "// its name, with the glyph placed as in the source artwork, so icons of one size line up.\n"
        "#pragma once\n\n"
        '#include "gfx/canvas.h"\n\n'
        "namespace gfx::icon {\n\n"
        f"extern const Bitmap\n{decls};\n\n"
        "}  // namespace gfx::icon\n"
    )
    data, defs = [], []
    for icon, ink in zip(icons, bitmaps):
        packed = np.packbits(ink, axis=1).tobytes()
        data.append(f"const uint8_t k_{icon.symbol}[] = {{\n{_wrap([f'{b},' for b in packed])}\n}};")
        defs.append(f"const Bitmap {icon.symbol} = {{k_{icon.symbol}, {icon.size}, {icon.size}}};")
    total = sum(((i.size + 7) // 8) * i.size for i in icons)
    cpp = (
        HEADER
        + f"// {len(icons)} icons, {total} bitmap bytes.\n\n"
        '#include "gfx/icons.h"\n\n'
        "namespace gfx::icon {\nnamespace {\n\n"
        + "\n".join(data)
        + "\n\n}  // namespace\n\n"
        + "\n".join(defs)
        + "\n\n}  // namespace gfx::icon\n"
    )
    return {OUT_H: header, OUT_CPP: cpp}


def specimens(icons: list[Icon], bitmaps: list[np.ndarray], out: Path):
    out.mkdir(parents=True, exist_ok=True)
    font = ImageFont.load_default()
    for scale, name in ((1, "icons.png"), (3, "icons@3x.png")):
        cell_w = max(150, 56 * scale + 20)
        columns = 6 if scale == 1 else 5
        row_heights = []
        for start in range(0, len(icons), columns):
            row_heights.append(max(i.size for i in icons[start:start + columns]) * scale + 22)
        sheet = Image.new("L", (cell_w * columns, sum(row_heights) + 8), 255)
        draw = ImageDraw.Draw(sheet)
        y = 4
        for row, start in enumerate(range(0, len(icons), columns)):
            for col, (icon, ink) in enumerate(zip(icons[start:start + columns],
                                                  bitmaps[start:start + columns])):
                tile = Image.fromarray((~ink).astype(np.uint8) * 255)
                if scale != 1:
                    tile = tile.resize((icon.size * scale, icon.size * scale), Image.NEAREST)
                x = col * cell_w + 4
                sheet.paste(tile, (x, y))
                draw.rectangle((x - 1, y - 1, x + tile.width, y + tile.height), outline=200)
                draw.text((x, y + row_heights[row] - 20), icon.symbol, fill=0, font=font)
            y += row_heights[row]
        sheet.save(out / name)
    print(f"specimens written to {out}")


def import_from(source: Path, icons: list[Icon]):
    SVG_DIR.mkdir(parents=True, exist_ok=True)
    for name in sorted({i.source for i in icons}):
        target = SVG_DIR / f"{name}.svg"
        if not target.is_file():
            if not (source / f"{name}.svg").is_file():
                sys.exit(f"gen_icons: Framework7 Icons has no '{name}'")
            shutil.copyfile(source / f"{name}.svg", target)
            print(f"imported {name}.svg")


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--check", action="store_true",
                        help="do not write; exit 1 if the generated files are stale")
    parser.add_argument("--specimens", metavar="DIR", type=Path,
                        help="also write the contact sheet to DIR")
    parser.add_argument("--import-from", metavar="DIR", type=Path,
                        help="copy missing SVGs from a Framework7 Icons svg/ directory")
    args = parser.parse_args()

    icons = read_list()
    if args.import_from:
        import_from(args.import_from, icons)
    bitmaps = [rasterise(icon) for icon in icons]
    files = emit(icons, bitmaps)
    used = {f"{i.source}.svg" for i in icons}
    unused = sorted(p.name for p in SVG_DIR.glob("*.svg") if p.name not in used)
    if args.check:
        changed = [str(p.relative_to(REPO)) for p, text in files.items()
                   if not p.is_file() or p.read_text(encoding="utf-8") != text]
        if changed or unused:
            print("gen_icons: stale, run tools/gen_icons.py:\n  "
                  + "\n  ".join(changed + [f"assets/icons/{n} (not in icons.txt)" for n in unused]),
                  file=sys.stderr)
            sys.exit(1)
        print("gen_icons: up to date")
    else:
        for path, text in files.items():
            path.parent.mkdir(parents=True, exist_ok=True)
            if not path.is_file() or path.read_text(encoding="utf-8") != text:
                path.write_text(text, encoding="utf-8")
        for name in unused:
            print(f"gen_icons: assets/icons/{name} is not in icons.txt; delete it")
        total = sum(((i.size + 7) // 8) * i.size for i in icons)
        print(f"{len(icons)} icons, {total} bitmap bytes + {8 * len(icons)} B of Bitmap records")
    if args.specimens:
        specimens(icons, bitmaps, args.specimens)


if __name__ == "__main__":
    main()
