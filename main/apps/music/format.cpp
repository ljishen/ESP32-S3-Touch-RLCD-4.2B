#include "apps/music/format.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "core/l10n.h"

namespace app::music {

using svc::audio::PlayState;
using svc::audio::Source;

std::string clockText(uint32_t ms) {
    uint32_t seconds = ms / 1000;
    char text[16];
    if (seconds >= 3600) {
        std::snprintf(text, sizeof text, "%u:%02u:%02u", static_cast<unsigned>(seconds / 3600),
                      static_cast<unsigned>(seconds / 60 % 60), static_cast<unsigned>(seconds % 60));
    } else {
        std::snprintf(text, sizeof text, "%u:%02u", static_cast<unsigned>(seconds / 60),
                      static_cast<unsigned>(seconds % 60));
    }
    return text;
}

std::string remainingText(uint32_t positionMs, uint32_t durationMs) {
    uint32_t total = durationMs / 1000, elapsed = std::min(positionMs / 1000, total);
    return "-" + clockText((total - elapsed) * 1000);
}

float progress(uint32_t positionMs, uint32_t durationMs) {
    if (durationMs == 0) return 0;
    return std::min(1.0f, static_cast<float>(positionMs) / static_cast<float>(durationMs));
}

uint32_t scrubPosition(float fraction, uint32_t durationMs) {
    double position = std::clamp(static_cast<double>(fraction), 0.0, 1.0) * durationMs;
    return static_cast<uint32_t>(std::lround(position));
}

std::string statusLine(const svc::audio::NowPlaying& now) {
    if (!now.error.empty()) return now.error;
    if (now.state == PlayState::Loading) {
        return now.source == Source::Radio ? L("正在缓冲…", "Buffering…") : L("正在载入…", "Loading…");
    }
    return now.subtitle;
}

bool offersPause(PlayState state) {
    return state == PlayState::Playing || state == PlayState::Loading;
}

std::vector<Section> sectionsOf(const std::vector<svc::audio::Track>& tracks) {
    std::vector<Section> sections;
    for (int i = 0; i < static_cast<int>(tracks.size()); ++i) {
        const std::string& album = tracks[static_cast<size_t>(i)].album;
        if (sections.empty() || sections.back().album != album) sections.push_back({album, i, 0});
        ++sections.back().count;
    }
    return sections;
}

}  // namespace app::music
