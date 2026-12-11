// UTF-8 helpers shared by text layout and anything that edits strings.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace core::utf8 {

inline constexpr uint32_t kReplacement = 0xFFFD;

// Decodes the code point at `index` and advances past it. Malformed input
// (stray continuation, truncated or overlong sequence, surrogate, > U+10FFFF)
// yields kReplacement and advances one byte, so decoding always makes progress.
// Returns 0 at the end of the string.
uint32_t decodeNext(std::string_view s, size_t& index);

// Number of code points (malformed bytes count as one each).
size_t length(std::string_view s);

// The longest prefix holding at most `maxCodePoints` code points.
std::string_view truncate(std::string_view s, size_t maxCodePoints);

// Writes the encoding of `codePoint` to `out` (room for 4 bytes); returns the byte count.
int encode(uint32_t codePoint, char* out);

// Undoes a second encoding: UTF-8 that something read as Latin-1 and encoded
// again, so "你" (E4 BD A0) arrives as "Ã¤Â½Â ". A no-break space the sender
// turned into a space is put back. Other text is returned as is.
std::string repairDoubleEncoding(std::string_view s);

// Ideographs, kana, hangul, CJK punctuation and full-width forms: characters that
// may be broken between without a space.
constexpr bool isCjk(uint32_t c) {
    return (c >= 0x2E80 && c <= 0x9FFF) || (c >= 0xAC00 && c <= 0xD7AF) ||
           (c >= 0xF900 && c <= 0xFAFF) || (c >= 0xFE30 && c <= 0xFE4F) ||
           (c >= 0xFF00 && c <= 0xFFEF) || (c >= 0x20000 && c <= 0x3FFFF);
}

}  // namespace core::utf8
