#include "core/utf8.h"

namespace core::utf8 {

uint32_t decodeNext(std::string_view s, size_t& index) {
    if (index >= s.size()) return 0;
    auto byte = [&](size_t i) { return static_cast<uint8_t>(s[i]); };
    uint8_t lead = byte(index);
    if (lead < 0x80) {
        ++index;
        return lead;
    }
    int extra = lead >= 0xF0 ? 3 : lead >= 0xE0 ? 2 : 1;
    // Smallest code point each length may encode; anything below is overlong.
    static constexpr uint32_t kMin[4] = {0, 0x80, 0x800, 0x10000};
    bool ok = lead >= 0xC0 && lead < 0xF8 && index + extra < s.size();
    uint32_t c = lead & (0x3F >> extra);
    for (int i = 1; ok && i <= extra; ++i) {
        uint8_t b = byte(index + i);
        ok = (b & 0xC0) == 0x80;
        c = (c << 6) | (b & 0x3F);
    }
    if (!ok || c < kMin[extra] || c > 0x10FFFF || (c >= 0xD800 && c <= 0xDFFF)) {
        ++index;
        return kReplacement;
    }
    index += extra + 1;
    return c;
}

size_t length(std::string_view s) {
    size_t n = 0;
    for (size_t i = 0; i < s.size(); ++n) decodeNext(s, i);
    return n;
}

std::string_view truncate(std::string_view s, size_t maxCodePoints) {
    size_t i = 0;
    for (size_t n = 0; n < maxCodePoints && i < s.size(); ++n) decodeNext(s, i);
    return s.substr(0, i);
}

int encode(uint32_t c, char* out) {
    if (c < 0x80) {
        out[0] = static_cast<char>(c);
        return 1;
    }
    int extra = c < 0x800 ? 1 : c < 0x10000 ? 2 : 3;
    static constexpr uint8_t kLead[4] = {0, 0xC0, 0xE0, 0xF0};
    out[0] = static_cast<char>(kLead[extra] | (c >> (6 * extra)));
    for (int i = 1; i <= extra; ++i)
        out[i] = static_cast<char>(0x80 | ((c >> (6 * (extra - i))) & 0x3F));
    return extra + 1;
}

std::string repairDoubleEncoding(std::string_view s) {
    std::string bytes;
    bool high = false;
    for (size_t i = 0; i < s.size();) {
        const uint32_t c = decodeNext(s, i);
        // Beyond Latin-1 (malformed input included): not double-encoded.
        if (c > 0xFF) return std::string(s);
        high |= c >= 0x80;
        bytes += static_cast<char>(c);
    }
    if (!high) return std::string(s);
    // Servers that tidy whitespace turn the no-break space U+00A0 into a
    // space and merge it with a space after it, so a character ending in byte
    // A0 ("传": E4 BC A0) arrives one byte short with a space after it. Before
    // ASCII (" - ") the space was a real one too; between characters it was not.
    for (size_t i = 0; i < bytes.size(); ++i) {
        const uint8_t lead = static_cast<uint8_t>(bytes[i]);
        const size_t extra = lead >= 0xF0 ? 3 : lead >= 0xE0 ? 2 : lead >= 0xC0 ? 1 : 0;
        size_t have = 0;
        while (have < extra && i + 1 + have < bytes.size() &&
               (static_cast<uint8_t>(bytes[i + 1 + have]) & 0xC0) == 0x80) {
            ++have;
        }
        const size_t space = i + 1 + have;
        // Only three- and four-byte characters (CJK): a two-byte lead before a
        // space is Latin-1 text such as "Weiß Rose", which is not double-encoded.
        if (extra >= 2 && have + 1 == extra && space < bytes.size() && bytes[space] == ' ') {
            const bool between = space + 1 < bytes.size() && static_cast<uint8_t>(bytes[space + 1]) >= 0x80;
            if (between) bytes[space] = static_cast<char>(0xA0);
            else bytes.insert(space, 1, static_cast<char>(0xA0));
            have += 1;
        }
        i += have;
    }
    for (size_t i = 0; i < bytes.size();) {
        if (decodeNext(bytes, i) == kReplacement) return std::string(s);
    }
    return bytes;
}

}  // namespace core::utf8
