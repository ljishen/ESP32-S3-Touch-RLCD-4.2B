// Music's text and arithmetic, kept apart from the views so it can be tested.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "svc/audio.h"

namespace app::music {

// "0:07", "3:25", "1:02:03".
std::string clockText(uint32_t ms);
// Time left as the scrubber shows it, "-2:53". Counted in whole seconds on both
// sides, so elapsed and remaining always add up to the duration.
std::string remainingText(uint32_t positionMs, uint32_t durationMs);

// Scrubber position 0..1 for a playback position, and back.
float progress(uint32_t positionMs, uint32_t durationMs);
uint32_t scrubPosition(float fraction, uint32_t durationMs);

// The line under the title: why playback stopped, that it is buffering, or the
// artist / station description.
std::string statusLine(const svc::audio::NowPlaying& now);

// True for the states in which the transport button offers Pause.
bool offersPause(svc::audio::PlayState state);

// The library as the list shows it: one section per run of tracks of an album
// (the service lists loose files first, then each folder).
struct Section {
    std::string album;  // empty for loose files
    int first;          // index of its first track
    int count;
};
std::vector<Section> sectionsOf(const std::vector<svc::audio::Track>& tracks);

}  // namespace app::music
