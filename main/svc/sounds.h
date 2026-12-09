// System sounds, synthesised from oscillators and envelopes (no recorded assets).
// Buffers are built on first use and kept: 48 kHz, 16-bit mono, peak about -6 dBFS.
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace svc::sounds {

enum class Sound : uint8_t {
    Tap, Toggle, Success, Error, AssistantBegin, AssistantEnd, Chime,
    Alarm,  // loopable
    Timer,  // loopable
    Count
};

// Plays once. Dropped while Do Not Disturb is active, except Alarm and Timer;
// Tap and Toggle also need the touch-sounds setting.
void play(Sound sound);
// Loops until stopped, ignoring Do Not Disturb (ringing). Returns 0 on failure.
int playLoop(Sound sound);
void stop(int handle);

// Builds a sound from scratch; the same samples every time.
std::vector<int16_t> synthesise(Sound sound);

struct Pcm {
    const int16_t* samples;
    size_t count;
};
// The synthesised buffer (built on first use); valid for the life of the program.
Pcm pcm(Sound sound);

}  // namespace svc::sounds
