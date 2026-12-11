// HTTP Live Streaming playlists (RFC 8216), as far as a live radio station
// needs them: a master playlist names the variants, a media playlist the
// segments to fetch in turn.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace core::hls {

struct Playlist {
    // A master playlist: the first variant's URL, which the server lists as
    // its preferred one. Empty in a media playlist.
    std::string variant;
    // A media playlist: absolute segment URLs, oldest first. The first has
    // sequence number firstSequence, the next one more.
    std::vector<std::string> segments;
    int64_t firstSequence = 0;
    uint32_t targetMs = 10000;  // the longest segment
};

// Reads `text`, fetched from `url`, into `out`. False when it is not a
// playlist, has nothing to play, or is encrypted.
bool parse(std::string_view text, const std::string& url, Playlist& out);

// `reference` relative to `base`, both URLs.
std::string resolve(const std::string& base, std::string_view reference);

// True when `url` names a playlist: its path ends in ".m3u8".
bool isPlaylist(std::string_view url);

}  // namespace core::hls
