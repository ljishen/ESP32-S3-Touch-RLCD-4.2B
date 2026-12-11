#include "core/hls.h"

#include <cctype>
#include <cstdlib>

namespace core::hls {
namespace {

std::string_view trimEnd(std::string_view text) {
    while (!text.empty() && (text.back() == '\r' || text.back() == ' ' || text.back() == '\t')) text.remove_suffix(1);
    return text;
}

// The value after "NAME:" when `line` is that tag.
bool tag(std::string_view line, std::string_view name, std::string_view& value) {
    if (!line.starts_with(name) || line.size() <= name.size() || line[name.size()] != ':') return false;
    value = line.substr(name.size() + 1);
    return true;
}

int64_t number(std::string_view text) { return std::strtoll(std::string(text).c_str(), nullptr, 10); }

// The end of "scheme://host" in `url`, or npos when it has no scheme.
size_t originEnd(std::string_view url) {
    const size_t scheme = url.find("://");
    if (scheme == std::string_view::npos) return scheme;
    const size_t path = url.find_first_of("/?#", scheme + 3);
    return path == std::string_view::npos ? url.size() : path;
}

}  // namespace

bool parse(std::string_view text, const std::string& url, Playlist& out) {
    out = Playlist{};
    if (text.starts_with("\xEF\xBB\xBF")) text.remove_prefix(3);
    bool first = true;
    bool variantNext = false;
    while (!text.empty()) {
        const size_t end = text.find('\n');
        const std::string_view line = trimEnd(text.substr(0, end));
        text.remove_prefix(end == std::string_view::npos ? text.size() : end + 1);
        if (first) {
            if (!line.starts_with("#EXTM3U")) return false;
            first = false;
            continue;
        }
        std::string_view value;
        if (line.empty()) {
            continue;
        } else if (line.starts_with("#EXT-X-STREAM-INF:")) {
            variantNext = true;
        } else if (tag(line, "#EXT-X-MEDIA-SEQUENCE", value)) {
            out.firstSequence = number(value);
        } else if (tag(line, "#EXT-X-TARGETDURATION", value)) {
            const int64_t seconds = number(value);
            if (seconds > 0 && seconds < 3600) out.targetMs = uint32_t(seconds * 1000);
        } else if (tag(line, "#EXT-X-KEY", value)) {
            if (value.find("METHOD=NONE") == std::string_view::npos) return false;
        } else if (line.front() == '#') {
            continue;  // other tags and comments
        } else if (variantNext) {
            if (out.variant.empty()) out.variant = resolve(url, line);
            variantNext = false;
        } else {
            out.segments.push_back(resolve(url, line));
        }
    }
    if (!out.variant.empty()) out.segments.clear();
    return !first && (!out.variant.empty() || !out.segments.empty());
}

std::string resolve(const std::string& base, std::string_view reference) {
    if (reference.starts_with("http://") || reference.starts_with("https://")) return std::string(reference);
    const size_t origin = originEnd(base);
    if (origin == std::string_view::npos) return std::string(reference);
    if (reference.starts_with("//")) return base.substr(0, base.find("://") + 1) + std::string(reference);
    if (reference.starts_with("/")) return base.substr(0, origin) + std::string(reference);
    const size_t query = base.find_first_of("?#", origin);
    const std::string path = base.substr(0, query);
    if (reference.starts_with("?")) return path + std::string(reference);
    const size_t slash = path.rfind('/');
    const std::string directory = slash == std::string::npos || slash < origin ? path + "/" : path.substr(0, slash + 1);
    return directory + std::string(reference);
}

bool isPlaylist(std::string_view url) {
    const std::string_view path = url.substr(0, url.find_first_of("?#"));
    static constexpr std::string_view kSuffix = ".m3u8";
    if (path.size() < kSuffix.size()) return false;
    const std::string_view tail = path.substr(path.size() - kSuffix.size());
    for (size_t i = 0; i < tail.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(tail[i])) != kSuffix[i]) return false;
    }
    return true;
}

}  // namespace core::hls
