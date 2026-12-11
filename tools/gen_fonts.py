#!/usr/bin/env python3
"""Rasterises the UI fonts to 1-bit gfx::FontFace tables.

Reads   assets/fonts/*.ttf            Inter (vendored)
        NotoSansCJK-Regular/Bold.ttc  Noto Sans CJK, SC face (Ubuntu: fonts-noto-cjk)
        assets/fonts/extra_chars.txt  characters the subset CJK faces always carry
        main/**/*.cpp, *.h            string literals, for the subset CJK faces
Writes  main/gfx/assets/fonts.h, font_ranges.cpp and one font_<face>.cpp per face.

    tools/gen_fonts.py                 regenerate
    tools/gen_fonts.py --check         exit 1 if the generated files are stale
    tools/gen_fonts.py --specimens build/host/specimens

The Noto directory comes from --noto-dir or $NOTO_CJK_DIR and defaults to
/usr/share/fonts/opentype/noto. The bitmaps depend on the FreeType build, so install
exactly the versions in tools/requirements.txt (freetype-py carries its own FreeType).
"""

from __future__ import annotations

import argparse
import os
import re
import sys
from dataclasses import dataclass, field
from pathlib import Path

import freetype
import numpy as np
from fontTools.ttLib import TTCollection, TTFont
from PIL import Image

REPO = Path(__file__).resolve().parent.parent
FONT_DIR = REPO / "assets" / "fonts"
OUT_DIR = REPO / "main" / "gfx" / "assets"
EXTRA_CHARS = FONT_DIR / "extra_chars.txt"
SOURCE_ROOT = REPO / "main"
DEFAULT_NOTO_DIR = "/usr/share/fonts/opentype/noto"
NOTO_FAMILY = "Noto Sans CJK SC"

# Inter vertical metrics in em (hhea ascender, descender), the same in every Inter file.
INTER_ASCENT = 1984 / 2048
INTER_DESCENT = 494 / 2048

# sizeof(gfx::Glyph), static_assert'ed in main/gfx/font.h; its bitmapOffset is 24 bits.
GLYPH_BYTES = 8

LATIN_EXTRA = "−–—…“”‘’℃℉€"
NUMERAL_CHARS = "0123456789:.,-−+%°/ APM"
# Punctuation that should sit at mid digit height in the numeral faces.
NUMERAL_CENTRED = ":-−+"


@dataclass(frozen=True)
class Face:
    name: str        # C++ symbol in gfx::face
    source: str      # Inter file name, or "noto:Regular" / "noto:Bold"
    size: int        # px per em
    charset: str     # latin | numeral | cjk_full | cjk_ui
    # A lighter Noto weight to draw a character from, with its strokes doubled where a gap
    # survives,
    # when this face's own rendering closes one of the character's counters.
    lighter: str = ""


@dataclass(frozen=True)
class Style:
    name: str        # gfx::type symbol
    latin: Face
    cjk: Face | None = None


def _text_style(name, inter, size, noto, charset, lighter=""):
    weight = inter.split("-")[1]
    family = "interDisplay" if inter.startswith("InterDisplay") else "inter"
    return Style(
        name,
        Face(f"{family}{weight}{size}", f"{inter}.ttf", size, "latin"),
        Face(f"notoSansSc{noto}{size}", f"noto:{noto}", size, charset, lighter),
    )


def _numeral_style(size, inter):
    weight = inter.split("-")[1]
    return Style(f"numeral{size}", Face(f"interDisplay{weight}{size}Numerals", f"{inter}.ttf",
                                        size, "numeral"))


STYLES = [
    _text_style("caption", "Inter-Medium", 12, "Regular", "cjk_ui"),
    _text_style("footnote", "Inter-Regular", 14, "Regular", "cjk_full"),
    _text_style("body", "Inter-Regular", 16, "Regular", "cjk_full"),
    # Inter SemiBold cannot exist at 16 px in one bit: its stems round to 2 px and its
    # horizontals to 1 px. Bold gives 2 px both ways and matches the CJK weight.
    _text_style("headline", "Inter-Bold", 16, "Bold", "cjk_full", lighter="Regular"),
    _text_style("title", "InterDisplay-Bold", 20, "Bold", "cjk_full", lighter="Regular"),
    _text_style("largeTitle", "InterDisplay-Bold", 26, "Bold", "cjk_ui"),
    _numeral_style(34, "InterDisplay-SemiBold"),
    _numeral_style(48, "InterDisplay-SemiBold"),
    _numeral_style(72, "InterDisplay-SemiBold"),
    _numeral_style(96, "InterDisplay-Bold"),
    _numeral_style(120, "InterDisplay-Bold"),
]


# ---------------------------------------------------------------------------------------
# Font loading

# Monochrome rendering through FreeType's auto-hinter: stems snap to whole pixels, so every
# stroke of a face has the same weight. Inter's own TrueType instructions do nothing in
# monochrome mode, and Noto's CFF hints leave some stems at 2 px next to 1 px ones.
LOAD_FLAGS = freetype.FT_LOAD_RENDER | freetype.FT_LOAD_TARGET_MONO | freetype.FT_LOAD_FORCE_AUTOHINT


class Source:
    """One font face opened at one pixel size."""

    def __init__(self, path: Path, index: int, size: int, tabular_digits: bool = False):
        tt = TTFont(str(path), fontNumber=index, lazy=True)
        self.cmap = dict(tt.getBestCmap())
        self.face = freetype.Face(str(path), index=index)
        self.face.set_pixel_sizes(0, size)
        # Only the digits take their `tnum` alternates: the feature also widens the period,
        # colon and space, which would loosen ordinary text.
        self.glyph_ids: dict[int, int] = {}
        if tabular_digits:
            mapping = _single_substitutions(tt, "tnum")
            for cp in range(0x30, 0x3A):
                name = self.cmap.get(cp)
                if name in mapping:
                    self.glyph_ids[cp] = tt.getGlyphID(mapping[name])

    def has(self, cp: int) -> bool:
        return cp in self.cmap

    def render(self, ch: str):
        """Returns (ink rows as a bool array cropped to the ink, x offset from the pen,
        y offset of the top row from the baseline (negative is above), advance)."""
        cp = ord(ch)
        self.face.load_glyph(self.glyph_ids.get(cp) or self.face.get_char_index(cp), LOAD_FLAGS)
        slot = self.face.glyph
        advance = (slot.advance.x + 32) >> 6
        if cp in self.glyph_ids:
            # The hinter rounds each digit's advance on its own. Tabular digits take the
            # designed width, with the ink kept centred as hinted.
            tabular = (slot.linearHoriAdvance + 0x8000) >> 16
            shift = (tabular - advance) // 2
            advance = tabular
        else:
            shift = 0
        bitmap = slot.bitmap
        if bitmap.rows == 0 or bitmap.width == 0:
            return np.zeros((0, 0), bool), 0, 0, advance
        packed = np.frombuffer(bytes(bitmap.buffer), np.uint8).reshape(bitmap.rows, bitmap.pitch)
        ink = np.unpackbits(packed, axis=1)[:, :bitmap.width].astype(bool)
        ink, dx, dy = _crop(ink)
        return ink, slot.bitmap_left + dx + shift, dy - slot.bitmap_top, advance


def _single_substitutions(tt: TTFont, feature: str) -> dict[str, str]:
    mapping: dict[str, str] = {}
    gsub = tt["GSUB"].table
    for record in gsub.FeatureList.FeatureRecord:
        if record.FeatureTag != feature:
            continue
        for lookup_index in record.Feature.LookupListIndex:
            for sub in gsub.LookupList.Lookup[lookup_index].SubTable:
                sub = getattr(sub, "ExtSubTable", sub)
                mapping.update(getattr(sub, "mapping", {}))
    return mapping


def _noto_path(noto_dir: Path, weight: str) -> tuple[Path, int]:
    path = noto_dir / f"NotoSansCJK-{weight}.ttc"
    if not path.is_file():
        sys.exit(f"gen_fonts: {path} not found. Install fonts-noto-cjk, or pass --noto-dir "
                 f"or set NOTO_CJK_DIR to the directory holding NotoSansCJK-Regular.ttc "
                 f"and NotoSansCJK-Bold.ttc.")
    collection = TTCollection(str(path), lazy=True)
    for index, tt in enumerate(collection.fonts):
        if tt["name"].getDebugName(1) == NOTO_FAMILY:
            return path, index
    sys.exit(f"gen_fonts: no '{NOTO_FAMILY}' face in {path}")


def _crop(ink: np.ndarray):
    rows = np.flatnonzero(ink.any(axis=1))
    cols = np.flatnonzero(ink.any(axis=0))
    if rows.size == 0:
        return np.zeros((0, 0), bool), 0, 0
    return ink[rows[0]:rows[-1] + 1, cols[0]:cols[-1] + 1], int(cols[0]), int(rows[0])


# ---------------------------------------------------------------------------------------
# Rasterisation


def _thicken(ink: np.ndarray, axis: int) -> np.ndarray:
    """Adds one pixel after every stroke along `axis` (right or down) wherever the pixel
    after that is paper too, so strokes double up but a 1 px gap never closes."""
    if ink.size == 0:
        return ink
    a = np.moveaxis(ink, axis, 1)
    grown = np.zeros((a.shape[0], a.shape[1] + 1), bool)
    grown[:, :-1] = a
    before = np.zeros_like(grown)
    before[:, 1:] = grown[:, :-1]
    after = np.zeros_like(grown)
    after[:, :-1] = grown[:, 1:]
    grown |= before & ~after
    return np.moveaxis(grown, 1, axis)


def _counters(ink: np.ndarray) -> int:
    """Number of enclosed paper regions."""
    if ink.size == 0:
        return 0
    paper = np.pad(~ink, 1, constant_values=True)
    outside = np.zeros_like(paper)
    outside[0, :] = outside[-1, :] = outside[:, 0] = outside[:, -1] = True
    while True:
        grown = outside.copy()
        grown[1:, :] |= outside[:-1, :]
        grown[:-1, :] |= outside[1:, :]
        grown[:, 1:] |= outside[:, :-1]
        grown[:, :-1] |= outside[:, 1:]
        grown &= paper
        if (grown == outside).all():
            break
        outside = grown
    enclosed = paper & ~outside
    count = 0
    todo = {(int(y), int(x)) for y, x in zip(*np.nonzero(enclosed))}
    while todo:
        count += 1
        stack = [todo.pop()]
        while stack:
            y, x = stack.pop()
            for n in ((y + 1, x), (y - 1, x), (y, x + 1), (y, x - 1)):
                if n in todo:
                    todo.remove(n)
                    stack.append(n)
    return count


@dataclass
class GlyphData:
    cp: int
    ink: np.ndarray
    x: int
    y: int        # top row relative to the baseline
    advance: int


@dataclass
class FaceData:
    face: Face
    glyphs: list[GlyphData]
    line_height: int = 0
    ascent: int = 0
    shift: int = 0           # px the CJK face was raised to centre on the Latin caps
    lighter_count: int = 0   # glyphs drawn from Face.lighter
    ranges: list[tuple[int, int, int]] = field(default_factory=list)
    bitmap_bytes: int = 0

    def lookup(self, cp: int) -> GlyphData | None:
        return self._by_cp.get(cp)

    def index(self):
        self._by_cp = {g.cp: g for g in self.glyphs}
        self.ranges = []
        for i, g in enumerate(self.glyphs):
            if self.ranges and self.ranges[-1][0] + self.ranges[-1][1] == g.cp:
                first, count, start = self.ranges[-1]
                self.ranges[-1] = (first, count + 1, start)
            else:
                self.ranges.append((g.cp, 1, i))
        self.bitmap_bytes = sum((g.ink.size + 7) // 8 for g in self.glyphs)

    @property
    def flash_bytes(self) -> int:
        return self.bitmap_bytes + GLYPH_BYTES * len(self.glyphs)


def rasterise(face: Face, source: Source, charset: list[int],
              lighter: Source | None = None) -> FaceData:
    data = FaceData(face, [])
    for cp in charset:
        ink, x, y, advance = source.render(chr(cp))
        if lighter is not None and 0x4E00 <= cp <= 0x9FFF:
            thin, tx, ty, _ = lighter.render(chr(cp))
            if _counters(ink) < _counters(thin):
                ink, x, y = _crop(_thicken(_thicken(thin, 1), 0))[0], tx, ty
                data.lighter_count += 1
        data.glyphs.append(GlyphData(cp, ink, x, y, advance))
    return data


# ---------------------------------------------------------------------------------------
# Character sets


def gb2312_hanzi() -> list[int]:
    out = []
    for row in range(0xB0, 0xF8):
        for col in range(0xA1, 0xFF):
            try:
                out.append(ord(bytes([row, col]).decode("gb2312")))
            except UnicodeDecodeError:
                pass
    return out


def gb2312_symbols() -> list[int]:
    """GB 2312 rows 1-6: punctuation and symbols, numbered forms, kana, Greek."""
    out = []
    for row in range(0xA1, 0xA7):
        for col in range(0xA1, 0xFF):
            try:
                out.append(ord(bytes([row, col]).decode("gb2312")))
            except UnicodeDecodeError:
                pass
    return out


_LITERAL = re.compile(r'"((?:[^"\\\n]|\\.)*)"')


def scan_sources() -> set[int]:
    """Non-ASCII characters inside string literals under main/ (L("中文", "English") and
    any other literal), skipping the generated assets."""
    found: set[int] = set()
    for path in sorted(SOURCE_ROOT.rglob("*")):
        if path.suffix not in (".cpp", ".h") or OUT_DIR in path.parents:
            continue
        text = path.read_text(encoding="utf-8", errors="replace")
        for literal in _LITERAL.findall(text):
            found.update(ord(c) for c in literal if ord(c) >= 0x80 and c != "�")
    return found


def seed_chars() -> set[int]:
    found: set[int] = set()
    for line in EXTRA_CHARS.read_text(encoding="utf-8").splitlines():
        if not line.startswith("#"):
            found.update(ord(c) for c in line if ord(c) >= 0x80 and not c.isspace())
    return found


def latin_charset(source: Source) -> list[int]:
    wanted = set(range(0x20, 0x7F)) | set(range(0xA0, 0x100)) | {ord(c) for c in LATIN_EXTRA}
    wanted.discard(0xAD)  # soft hyphen
    return sorted(cp for cp in wanted if source.has(cp))


def cjk_charset(kind: str, source: Source, latin: set[int], ui: set[int]) -> list[int]:
    wanted = set(ui)
    if kind == "cjk_full":
        wanted |= set(gb2312_hanzi()) | set(gb2312_symbols())
        wanted |= set(range(0x3000, 0x3040)) | set(range(0xFF01, 0xFF5F)) | set(range(0xFFE0, 0xFFE6))
        wanted |= {ord(c) for c in "←↑→↓↖↗↘↙▲△▶▷▼▽◀◁○●★☆♪♫✓✕"}
    return sorted(cp for cp in wanted if cp not in latin and source.has(cp))


# ---------------------------------------------------------------------------------------
# Building a style: rasterise its faces and put them on one baseline


@dataclass
class StyleData:
    style: Style
    faces: list[FaceData]
    line_height: int
    ascent: int

    def glyph(self, cp: int):
        for f in self.faces:
            g = f.lookup(cp)
            if g is not None:
                return g
        return None


def _centre(glyphs) -> float:
    """Mean height of the ink centre above the baseline."""
    tops = [-(g.y + g.ink.shape[0] / 2) for g in glyphs if g.ink.size]
    return sum(tops) / len(tops)


def build_style(style: Style, noto_dir: Path, ui_chars: set[int], missing: set[int]) -> StyleData:
    f = style.latin
    src = Source(FONT_DIR / f.source, 0, f.size, tabular_digits=True)
    if f.charset == "numeral":
        latin = rasterise(f, src, sorted(ord(c) for c in NUMERAL_CHARS))
        digits = [g for g in latin.glyphs if 0x30 <= g.cp <= 0x39]
        top = min(g.y for g in digits)
        bottom = max(g.y + g.ink.shape[0] for g in digits)
        # The line box is exactly the digits, so centring the box centres the numerals.
        ascent, line_height = -top, bottom - top
        for g in latin.glyphs:
            if chr(g.cp) in NUMERAL_CENTRED:
                g.y = top + (line_height - g.ink.shape[0]) // 2
        faces = [latin]
    else:
        latin = rasterise(f, src, latin_charset(src))
        ascent = round(INTER_ASCENT * f.size)
        line_height = ascent + round(INTER_DESCENT * f.size)
        faces = [latin]
        if style.cjk is not None:
            c = style.cjk
            path, index = _noto_path(noto_dir, c.source.split(":")[1])
            csrc = Source(path, index, c.size)
            lighter = Source(*_noto_path(noto_dir, c.lighter), c.size) if c.lighter else None
            have = {g.cp for g in latin.glyphs}
            missing.update(cp for cp in ui_chars if cp not in have and not csrc.has(cp))
            cjk = rasterise(c, csrc, cjk_charset(c.charset, csrc, have, ui_chars), lighter)
            # Raise or lower the CJK face by whole pixels so the average ideograph is
            # centred on the Latin capitals.
            caps = _centre([g for g in latin.glyphs if chr(g.cp) in "HEIT"])
            hanzi = _centre([g for g in cjk.glyphs if 0x4E00 <= g.cp <= 0x9FFF])
            cjk.shift = int(np.floor(caps - hanzi + 0.5))
            for g in cjk.glyphs:
                g.y -= cjk.shift
            faces.append(cjk)
    for face in faces:
        face.line_height, face.ascent = line_height, ascent
        face.index()
        for g in face.glyphs:
            h, w = g.ink.shape if g.ink.size else (0, 0)
            y = ascent + g.y
            if not (w <= 255 and h <= 255 and -128 <= g.x <= 127 and -128 <= y <= 127
                    and 0 <= g.advance <= 255):
                sys.exit(f"gen_fonts: U+{g.cp:04X} in {face.face.name} does not fit gfx::Glyph")
    return StyleData(style, faces, line_height, ascent)


def build_all(noto_dir: Path) -> tuple[list[StyleData], set[int]]:
    ui_chars = scan_sources() | seed_chars()
    missing: set[int] = set()
    return [build_style(s, noto_dir, ui_chars, missing) for s in STYLES], missing


# ---------------------------------------------------------------------------------------
# C++ output

HEADER = "// Generated by tools/gen_fonts.py. Do not edit.\n"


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


def _pack(ink: np.ndarray) -> bytes:
    """The glyph's rows one after the other, without padding (gfx::Glyph)."""
    if ink.size == 0:
        return b""
    return np.packbits(ink.ravel()).tobytes()


def _describe(face: Face) -> str:
    if face.source.startswith("noto:"):
        text = f"Noto Sans CJK SC {face.source[5:]}"
    else:
        stem = face.source[:-4]
        family, weight = stem.split("-")
        text = f"{'Inter Display' if family == 'InterDisplay' else 'Inter'} {weight}"
    text += f" {face.size} px"
    if face.lighter:
        text += f" ({face.lighter} with doubled strokes where {face.source[5:]} closes a counter)"
    return text


def emit(styles: list[StyleData]) -> dict[str, str]:
    files: dict[str, str] = {}
    range_tables: list[list[tuple[int, int, int]]] = []
    faces = [f for s in styles for f in s.faces]

    def table_index(ranges):
        if ranges not in range_tables:
            range_tables.append(ranges)
        return range_tables.index(ranges)

    for fd in faces:
        blob = bytearray()
        rows = []
        for g in fd.glyphs:
            h, w = g.ink.shape if g.ink.size else (0, 0)
            offset = len(blob) if g.ink.size else 0
            if offset >= 1 << 24:
                sys.exit(f"gen_fonts: {fd.face.name} has more bitmap bytes than gfx::Glyph can address")
            blob += _pack(g.ink)
            rows.append(f"{{{offset},{w},{h},{g.x},{fd.ascent + g.y},{g.advance}}},")
        t = table_index(fd.ranges)
        name = fd.face.name
        files[f"font_{_snake(name)}.cpp"] = (
            HEADER
            + f"// {_describe(fd.face)}: {len(fd.glyphs)} glyphs, {len(fd.ranges)} ranges, "
            f"{len(blob)} bitmap bytes.\n\n"
            '#include "gfx/assets/font_ranges.h"\n#include "gfx/assets/fonts.h"\n\n'
            "namespace gfx::face {\nnamespace {\n\n"
            f"const uint8_t kBitmaps[] = {{\n{_wrap([f'{b},' for b in blob])}\n}};\n\n"
            f"const Glyph kGlyphs[] = {{\n{_wrap(rows)}\n}};\n\n"
            "}  // namespace\n\n"
            f"const FontFace {name} = {{detail::kRanges{t}, {len(fd.ranges)}, kGlyphs, kBitmaps, "
            f"{fd.line_height}, {fd.ascent}}};\n\n"
            "}  // namespace gfx::face\n"
        )

    decls = "\n".join(f"extern const FontFace {fd.face.name};  // {_describe(fd.face)}"
                      for fd in faces)
    metrics = "\n".join(
        f"inline constexpr uint8_t k{s.style.name[0].upper()}{s.style.name[1:]}LineHeight = "
        f"{s.line_height}, k{s.style.name[0].upper()}{s.style.name[1:]}Ascent = {s.ascent};"
        for s in styles)
    files["fonts.h"] = (
        HEADER
        + "// Bitmap faces for gfx/typography.h. The faces of one text style share a line box\n"
        "// and a baseline.\n#pragma once\n\n"
        '#include "gfx/font.h"\n\n'
        "namespace gfx::face {\n\n"
        f"{decls}\n\n"
        "// Line box of each text style: every face in its chain has the same two values.\n"
        f"{metrics}\n\n"
        "}  // namespace gfx::face\n"
    )
    files["font_ranges.h"] = (
        HEADER
        + "// Code point ranges, shared by faces that cover the same characters.\n#pragma once\n\n"
        '#include "gfx/font.h"\n\n'
        "namespace gfx::face::detail {\n\n"
        + "\n".join(f"extern const GlyphRange kRanges{i}[{len(r)}];"
                    for i, r in enumerate(range_tables))
        + "\n\n}  // namespace gfx::face::detail\n"
    )
    files["font_ranges.cpp"] = (
        HEADER
        + '\n#include "gfx/assets/font_ranges.h"\n\n'
        "namespace gfx::face::detail {\n\n"
        + "\n\n".join(
            f"const GlyphRange kRanges{i}[{len(r)}] = {{\n"
            + _wrap([f"{{0x{a:X},{n},{s}}}," for a, n, s in r]) + "\n};"
            for i, r in enumerate(range_tables))
        + "\n\n}  // namespace gfx::face::detail\n"
    )
    return files


def _snake(name: str) -> str:
    return re.sub(r"(?<=[a-z0-9])(?=[A-Z])|(?<=[A-Za-z])(?=[0-9])", "_", name).lower()


def stale(files: dict[str, str]) -> list[str]:
    out = []
    for name, text in files.items():
        path = OUT_DIR / name
        if not path.is_file() or path.read_text(encoding="utf-8") != text:
            out.append(name)
    for path in sorted(OUT_DIR.glob("font*")):
        if path.name not in files:
            out.append(f"{path.name} (no longer generated)")
    return out


def write(files: dict[str, str]):
    OUT_DIR.mkdir(parents=True, exist_ok=True)
    for name, text in files.items():
        path = OUT_DIR / name
        if not path.is_file() or path.read_text(encoding="utf-8") != text:
            path.write_text(text, encoding="utf-8")
    for path in OUT_DIR.glob("font*"):
        if path.name not in files:
            path.unlink()


def report(styles: list[StyleData]):
    tables = {}
    total = 0
    print(f"{'style':<11} {'face':<34} {'glyphs':>6} {'ranges':>6} {'bitmap B':>9} {'flash B':>9}  line/asc")
    for s in styles:
        for fd in s.faces:
            tables[tuple(fd.ranges)] = 8 * len(fd.ranges)
            total += fd.flash_bytes
            shift = f"  cjk raised {fd.shift} px" if fd.face.charset.startswith("cjk") else ""
            if fd.face.lighter:
                shift += f", {fd.lighter_count} from {fd.face.lighter}"
            print(f"{s.style.name:<11} {fd.face.name:<34} {len(fd.glyphs):>6} {len(fd.ranges):>6} "
                  f"{fd.bitmap_bytes:>9} {fd.flash_bytes:>9}  {fd.line_height}/{fd.ascent}{shift}")
    ranges = sum(tables.values())
    print(f"range tables ({len(tables)} distinct): {ranges} B")
    print(f"total flash: {total + ranges} B ({(total + ranges) / 1024:.0f} KiB)")


# ---------------------------------------------------------------------------------------
# Specimens: drawn from the same glyph data that goes into the C++ tables


class Sheet:
    """A 1-bit drawing surface with the text model of gfx::Canvas::drawText."""

    def __init__(self, width: int, height: int):
        self.px = np.zeros((height, width), bool)

    def text(self, s: str, x: int, y: int, style: StyleData, paper: bool = False) -> int:
        pen = x
        for ch in s:
            g = style.glyph(ord(ch))
            if g is None:
                continue
            if g.ink.size:
                self.blit(g.ink, pen + g.x, y + style.ascent + g.y, paper)
            pen += g.advance
        return pen - x

    def width(self, s: str, style: StyleData) -> int:
        return sum(g.advance for g in (style.glyph(ord(c)) for c in s) if g is not None)

    def blit(self, ink: np.ndarray, x: int, y: int, paper: bool = False):
        h, w = ink.shape
        x0, y0 = max(x, 0), max(y, 0)
        x1, y1 = min(x + w, self.px.shape[1]), min(y + h, self.px.shape[0])
        if x0 >= x1 or y0 >= y1:
            return
        part = ink[y0 - y:y1 - y, x0 - x:x1 - x]
        if paper:
            self.px[y0:y1, x0:x1] &= ~part
        else:
            self.px[y0:y1, x0:x1] |= part

    def rect(self, x, y, w, h, ink=True):
        self.px[max(y, 0):y + h, max(x, 0):x + w] = ink

    def round_rect(self, x, y, w, h, r, fill=True, outline=False):
        yy, xx = np.mgrid[0:h, 0:w]
        cx = np.clip(xx + 0.5, r, w - r)
        cy = np.clip(yy + 0.5, r, h - r)
        inside = (xx + 0.5 - cx) ** 2 + (yy + 0.5 - cy) ** 2 <= r * r
        if outline:
            inner = np.zeros_like(inside)
            if w > 2 and h > 2:
                r2 = max(r - 1, 0)
                yy, xx = np.mgrid[0:h - 2, 0:w - 2]
                cx = np.clip(xx + 0.5, r2, w - 2 - r2)
                cy = np.clip(yy + 0.5, r2, h - 2 - r2)
                inner[1:-1, 1:-1] = (xx + 0.5 - cx) ** 2 + (yy + 0.5 - cy) ** 2 <= r2 * r2
            inside &= ~inner
        self.px[y:y + h, x:x + w][inside[:self.px.shape[0] - y, :self.px.shape[1] - x]] = fill

    def hairline(self, x, y, w):
        self.px[y, x:x + w] = (np.arange(x, x + w) + y) % 2 == 0

    def save(self, path: Path, scale: int = 1):
        img = Image.fromarray((~self.px).astype(np.uint8) * 255).convert("1")
        if scale != 1:
            img = img.resize((img.width * scale, img.height * scale), Image.NEAREST)
        img.save(path)


SAMPLES = {
    "caption": ["9:41 周三 12月8日 腊月初十", "闹钟 秒表 计时器 资料库 广播", "Alarm Stopwatch Timer Library 100%",
                "时钟 日历 天气 照片 音乐 家庭 计算器 设置", "0123456789 12:34 −5° 68% AQI 42"],
    "footnote": ["无线局域网 已连接 · Home-5G", "上次更新: 今天 20:53, 版本 2.0.0 (1234)",
                 "Secondary text, values and footers 0123456789", "湿度 45% 体感 −3° 东北风 3 级 霾 赢 餐 警"],
    "body": ["无线局域网", "显示与亮度 Display & Brightness", "语言与地区 English (US) 简体中文",
             "The quick brown fox jumps over the lazy dog.", "今天 12月8日 星期二 0123456789 魔 藏 霾 曦"],
    "headline": ["设置 Settings", "软件更新 Software Update", "好 取消 完成 Done Cancel 储存空间",
                 "正在播放 Now Playing 12:34 魔 藏 霾 赢 警", "显示与亮度 闹钟 计算器 0123456789"],
    "title": ["空气质量 Air Quality 42 优", "日出 06:58 日落 17:02", "室内 Indoor 22.5° 藏 霾 赢"],
    "largeTitle": ["设置 Settings", "天气 音乐 时钟 日历", "Music 照片 12月"],
    "numeral34": ["20:53 −5° 68%", "0123456789 AM PM"],
    "numeral48": ["20:53 22.5°", "01:23.45 +8%"],
    "numeral72": ["−12° 20:53", "0123456789"],
    "numeral96": ["20:53", "12:47"],
    "numeral120": ["20:53", "12:47"],
}


def specimens(styles: list[StyleData], out: Path):
    out.mkdir(parents=True, exist_ok=True)
    by_name = {s.style.name: s for s in styles}
    for s in styles:
        lines = SAMPLES[s.style.name]
        gap = max(4, s.line_height // 4)
        probe = Sheet(1, 1)
        width = max(probe.width(t, s) for t in lines) + 16
        sheet = Sheet(width, 8 + len(lines) * (s.line_height + gap) + 8)
        for i, t in enumerate(lines):
            sheet.text(t, 8, 8 + i * (s.line_height + gap), s)
        sheet.save(out / f"fonts_{s.style.name}.png")
        if s.line_height < 40:
            sheet.save(out / f"fonts_{s.style.name}@3x.png", 3)
    _mock_settings(by_name, out)
    _mock_standby(by_name, out)
    print(f"specimens written to {out}")


def _icons():
    sys.path.insert(0, str(Path(__file__).resolve().parent))
    try:
        import gen_icons
        return {name: ink for name, ink in gen_icons.build_all()}
    except Exception as error:  # the mock still draws without icons
        print(f"gen_fonts: icons unavailable for the mock ({error})")
        return {}


def _mock_settings(st: dict[str, StyleData], out: Path):
    icons = _icons()
    sh = Sheet(400, 300)
    sh.text("20:53", 14, 3, st["caption"])
    for name, x in (("wifi_16", 344), ("bolt_fill_12", 326)):
        if name in icons:
            sh.blit(icons[name], x - icons[name].shape[1] + 16, 2 + (16 - icons[name].shape[0]) // 2)
    sh.round_rect(366, 5, 20, 10, 3, outline=True)
    sh.rect(368, 7, 12, 6)
    sh.rect(386, 8, 2, 4)
    sh.text("设置", 14, 24, st["largeTitle"])
    rows = [("wifi_20", "无线局域网", "Home-5G"), ("speaker_2_fill_20", "声音", ""),
            ("moon_fill_20", "专注模式", "关"), ("sun_max_fill_20", "显示与亮度", "自动"),
            ("mic_fill_20", "小智", "已连接")]
    top = 62
    sh.round_rect(12, top, 376, 40 * len(rows), 12, outline=True)
    for i, (icon, title, value) in enumerate(rows):
        y = top + 40 * i
        if i:
            sh.hairline(26 + 30, y, 376 - 44)
        x = 26
        if icon in icons:
            ink = icons[icon]
            sh.blit(ink, x + (20 - ink.shape[1]) // 2, y + (40 - ink.shape[0]) // 2)
        x += 30
        sh.text(title, x, y + (40 - st["body"].line_height) // 2, st["body"])
        right = 388 - 14
        if "chevron_right_12" in icons:
            ink = icons["chevron_right_12"]
            sh.blit(ink, right - ink.shape[1], y + (40 - ink.shape[0]) // 2)
            right -= ink.shape[1] + 6
        if value:
            w = sh.width(value, st["footnote"])
            sh.text(value, right - w, y + (40 - st["footnote"].line_height) // 2, st["footnote"])
    sh.round_rect(146, 291, 108, 4, 2)
    sh.save(out / "mock_settings.png")
    sh.save(out / "mock_settings@2x.png", 2)


def _mock_standby(st: dict[str, StyleData], out: Path):
    sh = Sheet(400, 300)
    n = st["numeral120"]
    date = "12月8日 星期二  腊月初十"
    w = sh.width(date, st["title"])
    sh.text(date, (400 - w) // 2, 58, st["title"])
    w = sh.width("20:53", n)
    sh.text("20:53", (400 - w) // 2, 104, n)
    foot = "室内 22.5°  湿度 45%  ·  晴 −3° / 6°"
    w = sh.width(foot, st["body"])
    sh.text(foot, (400 - w) // 2, 222, st["body"])
    sh.save(out / "mock_standby.png")
    sh.save(out / "mock_standby@2x.png", 2)


# ---------------------------------------------------------------------------------------


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--check", action="store_true",
                        help="do not write; exit 1 if the generated files are stale")
    parser.add_argument("--specimens", metavar="DIR", type=Path,
                        help="also write specimen PNGs to DIR")
    parser.add_argument("--noto-dir", type=Path,
                        default=Path(os.environ.get("NOTO_CJK_DIR", DEFAULT_NOTO_DIR)),
                        help="directory holding NotoSansCJK-Regular.ttc and NotoSansCJK-Bold.ttc")
    args = parser.parse_args()

    styles, missing = build_all(args.noto_dir)
    if missing:
        print("gen_fonts: no glyph in any face for: "
              + " ".join(f"U+{cp:04X}" for cp in sorted(missing)), file=sys.stderr)
    files = emit(styles)
    if args.check:
        changed = stale(files)
        if changed:
            print("gen_fonts: stale, run tools/gen_fonts.py:\n  " + "\n  ".join(changed),
                  file=sys.stderr)
            sys.exit(1)
        print("gen_fonts: up to date")
    else:
        write(files)
        report(styles)
    if args.specimens:
        specimens(styles, args.specimens)


if __name__ == "__main__":
    main()
