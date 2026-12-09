// Text styles. Each is a Latin face (Inter) followed by a CJK face (Noto Sans SC) on one
// baseline; the numeral styles are Inter Display digits only.
#pragma once

#include "gfx/font.h"

namespace gfx::type {

// Text: 0x20..0x7E, Latin-1 and common punctuation from Inter; Chinese from Noto.
// footnote, body, headline and title carry all of GB 2312. caption and largeTitle carry
// only the characters found in string literals under main/ and in
// assets/fonts/extra_chars.txt, so rerun tools/gen_fonts.py after adding UI strings;
// any other GB 2312 character is drawn from footnote's or title's face (a size off,
// on the same baseline), so runtime text is never lost. A character no face has is
// a small hollow square.
// The line box follows Inter's ascender and descender; a few accented capitals and '|'
// reach 1 px outside it.
extern const Font caption;     // 12 px, line 15: status bar, badges, tab labels
extern const Font footnote;    // 14 px, line 17: secondary text
extern const Font body;        // 16 px, line 20: rows, paragraphs
extern const Font headline;    // 16 px bold, line 20: nav titles, buttons, emphasis
extern const Font title;       // 20 px bold, line 24: card titles
extern const Font largeTitle;  // 26 px bold, line 31: screen titles

// Numerals: 0-9 : . , - − + % ° / space and A P M. Digits are tabular. The line box is
// exactly the height of the digits (25, 35, 54, 73 and 90 px), so centring the box centres
// the number; ':', '-', '−' and '+' sit at mid height and ',' hangs below the box.
extern const Font numeral34;
extern const Font numeral48;
extern const Font numeral72;
extern const Font numeral96;   // 62 px per digit, ':' 24 px: "20:53" is 272 px wide
extern const Font numeral120;  // 77 px per digit, ':' 30 px: "20:53" is 338 px wide

}  // namespace gfx::type
