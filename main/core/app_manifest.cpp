#include "core/app_manifest.h"

#include <algorithm>
#include <cctype>

#include "core/json.h"

namespace core {

namespace {

// PBM header fields are separated by whitespace, with '#' comments to the end of the line.
bool pbmNumber(std::string_view file, size_t& i, int& out) {
    auto space = [&] { return std::isspace(static_cast<unsigned char>(file[i])) != 0; };
    for (;;) {
        while (i < file.size() && space()) ++i;
        if (i < file.size() && file[i] == '#') {
            while (i < file.size() && file[i] != '\n') ++i;
            continue;
        }
        break;
    }
    out = 0;
    size_t start = i;
    while (i < file.size() && file[i] >= '0' && file[i] <= '9' && i - start < 5) out = out * 10 + (file[i++] - '0');
    return i > start;
}

bool validText(const Json& text, size_t maxBytes) {
    return text.isString() && !text.asString().empty() && text.asString().size() <= maxBytes;
}

// A language tag as BCP 47 spells one: a 2- or 3-letter language in lower
// case, then optional subtags of letters and digits (zh, en, pt-BR, zh-Hant).
bool validLanguageTag(std::string_view tag) {
    size_t part = 0, run = 0;
    for (char c : tag) {
        if (c == '-') {
            if (run == 0 || (part == 0 && run < 2)) return false;
            ++part;
            run = 0;
        } else if (part == 0 ? (c >= 'a' && c <= 'z')
                             : ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))) {
            if (++run > (part == 0 ? 3u : 8u)) return false;
        } else {
            return false;
        }
    }
    return run >= (part == 0 ? 2u : 1u);
}

bool sameLetters(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i]))) return false;
    }
    return true;
}

// How well a valid tag names the Simplified Chinese the host shows, best first:
// 0 "zh", 1 a Hans script (zh-Hans, zh-Hans-CN), 2 a region that writes it
// (zh-CN, zh-SG, zh-MY); -1 for anything else (zh-Hant, zh-TW, zh-HK, other languages).
int simplifiedChineseRank(std::string_view tag) {
    if (tag == "zh") return 0;
    if (tag.substr(0, 3) != "zh-") return -1;
    std::string_view rest = tag.substr(3);
    std::string_view first = rest.substr(0, rest.find('-'));
    if (sameLetters(first, "hans")) return 1;
    if (sameLetters(first, "cn") || sameLetters(first, "sg") || sameLetters(first, "my")) return 2;
    return -1;
}

}  // namespace

bool validAppId(std::string_view id) {
    if (id.size() > kMaxAppIdLength) return false;
    size_t dots = 0, run = 0;
    bool digitsOnly = true;  // the part read so far
    for (char c : id) {
        if (c == '.') {
            if (run == 0) return false;
            ++dots;
            run = 0;
            digitsOnly = true;
        } else if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-') {
            ++run;
            digitsOnly = digitsOnly && c >= '0' && c <= '9';
        } else {
            return false;
        }
    }
    // Kept free for <id>.<number>: a last part of digits only would read as one.
    return dots > 0 && run > 0 && !digitsOnly;
}

bool validAppVersion(std::string_view version) {
    int parts = 0;
    size_t digits = 0;
    char first = 0;
    for (char c : version) {
        if (c >= '0' && c <= '9') {
            if (digits == 0) first = c;
            if (++digits > 9 || (digits == 2 && first == '0')) return false;
        } else if (c != '.' || digits == 0 || ++parts == 3) {
            return false;
        } else {
            digits = 0;
        }
    }
    return parts == 2 && digits > 0;
}

// "en" is shown for any language the map lacks. The Chinese text comes from
// "zh", else from a Simplified Chinese tag (simplifiedChineseRank); other tags
// are checked and kept out of the table.
bool readLocalized(const Json& texts, size_t maxBytes, std::string& zh, std::string& en) {
    if (!texts.isObject() || !validText(texts["en"], maxBytes)) return false;
    int best = -1;
    for (const auto& [tag, label] : texts.members()) {
        if (!validLanguageTag(tag) || !validText(label, maxBytes)) return false;
        int rank = simplifiedChineseRank(tag);
        if (rank >= 0 && (best < 0 || rank < best)) {
            best = rank;
            zh = label.asString();
        }
    }
    en = texts["en"].asString();
    if (best < 0) zh = en;
    return true;
}

bool readAppName(const Json& name, std::string& zh, std::string& en) {
    return readLocalized(name, kMaxAppNameBytes, zh, en);
}

bool readAppRoutes(const Json& routes, AppRoutes& out) {
    out.clear();
    if (routes.isNull()) return true;
    if (!routes.isObject() || routes.members().size() > kMaxAppRoutes) return false;
    for (const auto& [name, screen] : routes.members()) {
        bool named = !name.empty() && name.size() <= kMaxAppRouteLength &&
                     std::all_of(name.begin(), name.end(), [](char c) {
                         return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_';
                     });
        if (!named || !screen.isNumber() || screen.asDouble() != static_cast<double>(screen.asInt()) ||
            screen.asInt() < 1 || screen.asInt() > kMaxAppRouteScreen) {
            out.clear();
            return false;
        }
        out.emplace_back(name, static_cast<int>(screen.asInt()));
    }
    return true;
}

std::string_view pbmBits(std::string_view pbm, int width, int height) {
    if (pbm.size() < 2 || pbm[0] != 'P' || pbm[1] != '4') return {};
    size_t i = 2;
    int w = 0, h = 0;
    if (!pbmNumber(pbm, i, w) || !pbmNumber(pbm, i, h) || w != width || h != height) return {};
    // Exactly one whitespace character ends the header.
    if (i >= pbm.size() || !std::isspace(static_cast<unsigned char>(pbm[i]))) return {};
    ++i;
    if (pbm.size() - i != static_cast<size_t>((width + 7) / 8) * static_cast<size_t>(height)) return {};
    return pbm.substr(i);
}

std::string_view appIconBits(std::string_view pbm) { return pbmBits(pbm, kAppIconSize, kAppIconSize); }

}  // namespace core
