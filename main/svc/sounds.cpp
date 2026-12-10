#include "svc/sounds.h"

#include <algorithm>
#include <cmath>
#include <mutex>
#include <vector>

#include "hal/audio.h"
#include "svc/notify.h"
#include "svc/settings.h"

namespace svc::sounds {
namespace {

constexpr float kRate = hal::audio::kSampleRate;
constexpr float kTau = 6.2831853f;
constexpr float kPeak = 0.5f;  // -6 dBFS: leaves headroom when mixed over media

using Wave = std::vector<float>;

struct Partial {
    float ratio;  // frequency relative to the fundamental
    float gain;
    float decay;  // time constant relative to the note's
};

// Struck-bar spectra: the overtones are inharmonic and die faster than the
// fundamental, which is what makes a sine read as wood or metal.
constexpr Partial kMarimba[] = {{1.0f, 1.0f, 1.0f}, {3.93f, 0.28f, 0.30f}, {9.6f, 0.07f, 0.12f}};
constexpr Partial kBell[] = {{1.0f, 1.0f, 1.0f}, {2.0f, 0.45f, 0.75f}, {2.76f, 0.30f, 0.55f},
                             {5.40f, 0.16f, 0.30f}, {8.93f, 0.06f, 0.18f}};
constexpr Partial kPure[] = {{1.0f, 1.0f, 1.0f}, {2.0f, 0.12f, 0.6f}};

Wave silence(float seconds) { return Wave(static_cast<size_t>(seconds * kRate), 0.0f); }

// Adds a struck note at `at` seconds: each partial decays exponentially with time
// constant tau * partial.decay, behind a 2 ms attack so the onset does not click.
template <size_t N>
void strike(Wave& out, float at, float hz, float gain, float tau, const Partial (&partials)[N]) {
    const size_t start = static_cast<size_t>(at * kRate);
    for (const Partial& p : partials) {
        const float step = kTau * hz * p.ratio / kRate;
        const float fall = std::exp(-1.0f / (tau * p.decay * kRate));
        float env = gain * p.gain;
        // The sine comes from a rotating phasor, not sin(step * t): on the
        // device the library sine takes microseconds for the large arguments
        // late in a note, and the alarm's 800 000 samples held the UI thread
        // past the watchdog.
        const float stepCos = std::cos(step), stepSin = std::sin(step);
        float sine = 0.0f, cosine = 1.0f;
        for (size_t i = start; i < out.size() && env > 1e-4f; ++i, env *= fall) {
            const float t = static_cast<float>(i - start);
            const float attack = t < 96.0f ? t / 96.0f : 1.0f;
            out[i] += env * attack * sine;
            const float next = sine * stepCos + cosine * stepSin;
            cosine = cosine * stepCos - sine * stepSin;
            sine = next;
        }
    }
}

// A tone under a raised-cosine window: no transients at either end.
void blip(Wave& out, float at, float seconds, float hz, float gain) {
    const size_t start = static_cast<size_t>(at * kRate);
    const size_t length = static_cast<size_t>(seconds * kRate);
    for (size_t i = 0; i < length && start + i < out.size(); ++i) {
        const float window = 0.5f - 0.5f * std::cos(kTau * static_cast<float>(i) / static_cast<float>(length));
        out[start + i] += gain * window * std::sin(kTau * hz * static_cast<float>(i) / kRate);
    }
}

Wave compose(Sound sound) {
    Wave w;
    switch (sound) {
    case Sound::Tap:  // a short wooden knock; a few ms of tone is inaudible on the speaker
        w = silence(0.020f);
        strike(w, 0, 1200.0f, 1, 0.005f, kMarimba);
        break;
    case Sound::Toggle:
        w = silence(0.030f);
        blip(w, 0, 0.012f, 1500, 0.8f);
        blip(w, 0.012f, 0.018f, 2100, 1);
        break;
    case Sound::Success:  // rising fifth
        w = silence(0.30f);
        strike(w, 0, 880.0f, 0.9f, 0.060f, kPure);
        strike(w, 0.085f, 1318.5f, 1, 0.070f, kPure);
        break;
    case Sound::Error:  // two low, slightly dissonant knocks
        w = silence(0.26f);
        strike(w, 0, 311.1f, 1, 0.035f, kMarimba);
        strike(w, 0.105f, 293.7f, 1, 0.045f, kMarimba);
        break;
    case Sound::AssistantBegin:  // rising: "I am listening"
        w = silence(0.22f);
        strike(w, 0, 659.3f, 0.8f, 0.045f, kPure);
        strike(w, 0.070f, 987.8f, 1, 0.050f, kPure);
        break;
    case Sound::AssistantEnd:  // the same interval falling
        w = silence(0.22f);
        strike(w, 0, 987.8f, 0.8f, 0.045f, kPure);
        strike(w, 0.070f, 659.3f, 1, 0.050f, kPure);
        break;
    case Sound::Chime:  // two soft bell notes, a major third apart
        w = silence(1.40f);
        strike(w, 0, 1046.5f, 1, 0.24f, kBell);
        strike(w, 0.42f, 830.6f, 0.9f, 0.26f, kBell);
        break;
    case Sound::Alarm: {  // marimba arpeggio in A major, twice, then a breath before the loop
        w = silence(2.40f);
        constexpr float kNotes[] = {440.0f, 554.4f, 659.3f, 880.0f, 659.3f, 554.4f};
        for (int phrase = 0; phrase < 2; ++phrase) {
            for (int i = 0; i < 6; ++i) {
                const float accent = i == 3 ? 1.0f : 0.8f;
                strike(w, static_cast<float>(phrase) * 0.96f + static_cast<float>(i) * 0.14f,
                       kNotes[i], accent, 0.11f, kMarimba);
            }
        }
        break;
    }
    case Sound::Timer:  // radial-style: three quick pings and a higher one, then a rest
        w = silence(1.00f);
        for (int i = 0; i < 3; ++i) strike(w, static_cast<float>(i) * 0.11f, 1568.0f, 0.85f, 0.030f, kPure);
        strike(w, 0.33f, 2093.0f, 1, 0.060f, kPure);
        break;
    case Sound::Count:
        break;
    }
    return w;
}

std::mutex gMutex;
std::vector<int16_t> gBuffers[static_cast<size_t>(Sound::Count)];

bool critical(Sound sound) { return sound == Sound::Alarm || sound == Sound::Timer; }

}  // namespace

// Normalises to kPeak and fades both ends over 1.5 ms (less for the shortest
// sounds) so a buffer starts and ends at exactly zero, also when it loops.
std::vector<int16_t> synthesise(Sound sound) {
    Wave w = compose(sound);
    const size_t fade = std::min<size_t>(72, w.size() / 4);
    for (size_t i = 0; i < fade; ++i) {
        const float k = static_cast<float>(i) / static_cast<float>(fade);
        w[i] *= k;
        w[w.size() - 1 - i] *= k;
    }
    float peak = 1e-6f;
    for (float v : w) peak = std::max(peak, std::fabs(v));
    std::vector<int16_t> pcm(w.size());
    for (size_t i = 0; i < w.size(); ++i) {
        pcm[i] = static_cast<int16_t>(std::lround(w[i] / peak * kPeak * 32767.0f));
    }
    return pcm;
}

Pcm pcm(Sound sound) {
    std::lock_guard lock(gMutex);
    auto& buffer = gBuffers[static_cast<size_t>(sound)];
    if (buffer.empty()) buffer = synthesise(sound);
    return {buffer.data(), buffer.size()};
}

void play(Sound sound) {
    // The touch setting first: it is off on most devices and every tap asks.
    const bool touch = sound == Sound::Tap || sound == Sound::Toggle;
    if (touch && !svc::settings::getBool(svc::settings::key::kTouchSounds)) return;
    if (!critical(sound) && svc::notify::quietNow()) return;
    const Pcm p = pcm(sound);
    hal::audio::playPcm(p.samples, p.count, false);
}

int playLoop(Sound sound) {
    const Pcm p = pcm(sound);
    return hal::audio::playPcm(p.samples, p.count, true);
}

void stop(int handle) {
    if (handle != 0) hal::audio::stopPcm(handle);
}

}  // namespace svc::sounds
