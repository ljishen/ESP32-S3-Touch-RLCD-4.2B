#include <string>

#include "core/crc32.h"
#include "core/utf8.h"
#include "test.h"

using namespace core;

TEST(utf8_decodes_all_lengths) {
    std::string_view s = "a\xC3\xA9\xE4\xBD\xA0\xF0\x9F\x98\x80";  // a é 你 😀
    size_t i = 0;
    CHECK_EQ(utf8::decodeNext(s, i), 0x61u);
    CHECK_EQ(utf8::decodeNext(s, i), 0xE9u);
    CHECK_EQ(utf8::decodeNext(s, i), 0x4F60u);
    CHECK_EQ(utf8::decodeNext(s, i), 0x1F600u);
    CHECK_EQ(i, s.size());
    CHECK_EQ(utf8::decodeNext(s, i), 0u);
    CHECK_EQ(i, s.size());
}

TEST(utf8_replaces_malformed_input) {
    auto all = [](std::string_view s) {
        std::u32string out;
        for (size_t i = 0; i < s.size();) out.push_back(static_cast<char32_t>(utf8::decodeNext(s, i)));
        return out;
    };
    CHECK(all("\x80x") == U"\xFFFDx");                 // stray continuation
    CHECK(all("\xE4\xBDx") == U"\xFFFD\xFFFDx");       // truncated by another character
    CHECK(all("\xE4\xBD") == U"\xFFFD\xFFFD");         // truncated by the end
    CHECK(all("\xC0\xAF") == U"\xFFFD\xFFFD");         // overlong '/'
    CHECK(all("\xED\xA0\x80") == U"\xFFFD\xFFFD\xFFFD");  // surrogate
    CHECK(all("\xF4\x90\x80\x80").size() == 4);        // above U+10FFFF
    CHECK(all("\xFFok") == U"\xFFFDok");
}

TEST(utf8_length_and_truncate) {
    std::string_view s = "ab\xE4\xBD\xA0\xE5\xA5\xBD!";  // ab你好!
    CHECK_EQ(utf8::length(s), 5u);
    CHECK_EQ(utf8::length(""), 0u);
    CHECK(utf8::truncate(s, 3) == "ab\xE4\xBD\xA0");
    CHECK(utf8::truncate(s, 0) == "");
    CHECK(utf8::truncate(s, 99) == s);
}

TEST(utf8_encode_round_trips) {
    for (uint32_t c : {0x24u, 0xE9u, 0x4F60u, 0xFFFDu, 0x1F600u}) {
        char buf[4];
        int n = utf8::encode(c, buf);
        size_t i = 0;
        CHECK_EQ(utf8::decodeNext(std::string_view(buf, static_cast<size_t>(n)), i), c);
        CHECK_EQ(i, static_cast<size_t>(n));
    }
}

TEST(utf8_is_cjk) {
    CHECK(utf8::isCjk(0x4F60));   // 你
    CHECK(utf8::isCjk(0x3002));   // 。
    CHECK(utf8::isCjk(0xFF0C));   // ，
    CHECK(utf8::isCjk(0x3042));   // あ
    CHECK(!utf8::isCjk('a'));
    CHECK(!utf8::isCjk(0xE9));
    CHECK(!utf8::isCjk(0x2026));  // …
}

TEST(crc32_known_value) {
    const uint8_t* s = reinterpret_cast<const uint8_t*>("123456789");
    CHECK_EQ(crc32(s, 9), 0xCBF43926u);
    CHECK_EQ(crc32(s + 4, 5, crc32(s, 4)), 0xCBF43926u);
}

TEST(utf8_repairs_double_encoding) {
    // "闫美强" as a station sent it: each UTF-8 byte taken for Latin-1 and encoded again.
    std::string twice;
    for (unsigned char byte : std::string("\xE9\x97\xAB\xE7\xBE\x8E\xE5\xBC\xBA")) {
        char out[4];
        twice.append(out, size_t(utf8::encode(byte, out)));
    }
    CHECK_EQ(utf8::repairDoubleEncoding(twice), std::string("\xE9\x97\xAB\xE7\xBE\x8E\xE5\xBC\xBA"));
    // As AsiaFM sends "赵传 - 我": the A0 that ends 传 (E4 BC A0) came as a space.
    std::string tidied;
    for (unsigned char byte : std::string("\xE8\xB5\xB5\xE4\xBC - \xE6\x88\x91")) {
        char out[4];
        tidied.append(out, size_t(utf8::encode(byte, out)));
    }
    CHECK_EQ(utf8::repairDoubleEncoding(tidied), std::string("\xE8\xB5\xB5\xE4\xBC\xA0 - \xE6\x88\x91"));
    tidied.clear();  // "传奇": the no-break space alone became the space
    for (unsigned char byte : std::string("\xE4\xBC \xE5\xA5\x87")) {
        char out[4];
        tidied.append(out, size_t(utf8::encode(byte, out)));
    }
    CHECK_EQ(utf8::repairDoubleEncoding(tidied), std::string("\xE4\xBC\xA0\xE5\xA5\x87"));
    // Left alone: proper UTF-8, plain ASCII, real Latin-1 accents, malformed input.
    CHECK_EQ(utf8::repairDoubleEncoding("\xE9\x97\xAB - Song"), std::string("\xE9\x97\xAB - Song"));
    CHECK_EQ(utf8::repairDoubleEncoding("Post Malone - Circles"), std::string("Post Malone - Circles"));
    CHECK_EQ(utf8::repairDoubleEncoding("Beyonc\xC3\xA9"), std::string("Beyonc\xC3\xA9"));
    CHECK_EQ(utf8::repairDoubleEncoding("Wei\xC3\x9F Rose"), std::string("Wei\xC3\x9F Rose"));
    CHECK_EQ(utf8::repairDoubleEncoding("CAF\xC3\x89 Del Mar"), std::string("CAF\xC3\x89 Del Mar"));
    CHECK_EQ(utf8::repairDoubleEncoding("a\xFF"), std::string("a\xFF"));
}
