#include "core/collation.h"

#include <algorithm>
#include <cctype>
#include <iterator>

#include "core/utf8.h"

namespace core::collation {

namespace {

// A key is the group in the top bits and the order within it below: digits,
// then one group per letter A to Z, then everything else.
constexpr int kGroupShift = 21;  // above any code point
constexpr uint32_t kDigits = 0;
constexpr uint32_t kOther = 27;

uint32_t group(char letter) {
    return static_cast<uint32_t>(letter - 'A' + 1);
}

// The GB 2312 rank of a level-1 hanzi, or -1.
int hanziRank(uint32_t c) {
    if (c > 0xFFFF) return -1;
    const uint16_t* end = kHanziCodes + kHanziCount;
    const uint16_t* at = std::lower_bound(kHanziCodes, end, static_cast<uint16_t>(c));
    return at != end && *at == c ? kHanziRanks[at - kHanziCodes] : -1;
}

char hanziInitial(int rank) {
    const Initial* after = std::upper_bound(kInitials, kInitials + kInitialCount, rank,
                                            [](int r, const Initial& i) { return r < i.rank; });
    return std::prev(after)->letter;  // kInitials[0] starts at rank 0
}

uint32_t charKey(uint32_t c) {
    if (c >= '0' && c <= '9') return kDigits << kGroupShift | (c - '0');
    if (c >= 'a' && c <= 'z') c -= 'a' - 'A';
    // A letter sorts before the hanzi of its initial: rank + 1 leaves 0 to it.
    if (c >= 'A' && c <= 'Z') return group(static_cast<char>(c)) << kGroupShift;
    if (int rank = hanziRank(c); rank >= 0) {
        return group(hanziInitial(rank)) << kGroupShift | static_cast<uint32_t>(rank + 1);
    }
    return kOther << kGroupShift | c;
}

}  // namespace

std::vector<uint32_t> key(std::string_view utf8) {
    std::vector<uint32_t> out;
    size_t at = 0;
    while (at < utf8.size()) out.push_back(charKey(utf8::decodeNext(utf8, at)));
    return out;
}

bool naturalLess(std::string_view a, std::string_view b) {
    size_t i = 0, j = 0;
    while (i < a.size() && j < b.size()) {
        const auto digit = [](char c) { return std::isdigit(static_cast<unsigned char>(c)) != 0; };
        if (digit(a[i]) && digit(b[j])) {
            size_t ie = i, je = j;
            while (ie < a.size() && digit(a[ie])) ++ie;
            while (je < b.size() && digit(b[je])) ++je;
            // Compare the runs as numbers: without leading zeros, longer is larger.
            std::string_view na = a.substr(i, ie - i), nb = b.substr(j, je - j);
            while (na.size() > 1 && na.front() == '0') na.remove_prefix(1);
            while (nb.size() > 1 && nb.front() == '0') nb.remove_prefix(1);
            if (na.size() != nb.size()) return na.size() < nb.size();
            if (na != nb) return na < nb;
            i = ie;
            j = je;
            continue;
        }
        const int ca = std::tolower(static_cast<unsigned char>(a[i]));
        const int cb = std::tolower(static_cast<unsigned char>(b[j]));
        if (ca != cb) return ca < cb;
        ++i;
        ++j;
    }
    if (a.size() - i != b.size() - j) return a.size() - i < b.size() - j;
    return a < b;  // equal apart from case or zeros: still a strict order
}

}  // namespace core::collation
