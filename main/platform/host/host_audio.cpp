// Simulator platform: nothing is heard; playback is bookkeeping on virtual time.
#include <algorithm>
#include <deque>
#include <map>
#include <string>
#include <utility>

#include "hal/audio.h"
#include "hal/hal.h"
#include "platform/host/host.h"
#include "platform/host/internal.h"

namespace {

using host::internal::uptimeMs;

constexpr uint64_t kForever = UINT64_MAX;
constexpr uint32_t kOpusFrameMs = 60;
constexpr uint32_t kDefaultFileMs = 180000;

struct State {
    int volume = 0;
    int nextHandle = 1;
    std::map<int, uint64_t> pcmEndMs;  // handle -> when the voice finishes

    hal::media::Status media;
    std::string mediaSource;
    size_t mediaPlays = 0;
    uint32_t fileDurationMs = kDefaultFileMs;
    uint64_t mediaResumedAtMs = 0;  // while Playing: when positionMs was last exact
    uint32_t loadDelayMs = 0;
    uint64_t mediaLoadedAtMs = 0;   // while Loading: when it turns to Playing

    bool wakeEnabled = false;
    bool wakePending = false;
    bool sessionActive = false;
    bool capturing = false;
    std::deque<std::string> micFrames;
    size_t playedFrames = 0;
    uint64_t speakingUntilMs = 0;
};

State g;

void dropFinishedPcm() {
    std::erase_if(g.pcmEndMs, [](const auto& voice) { return voice.second <= uptimeMs(); });
}

bool isStream(const std::string& source) {
    return source.rfind("http://", 0) == 0 || source.rfind("https://", 0) == 0;
}

// Folds the virtual time that passed while Playing into positionMs.
void settleMedia() {
    auto& media = g.media;
    if (media.state == hal::media::State::Loading && uptimeMs() >= g.mediaLoadedAtMs) {
        media.state = hal::media::State::Playing;
        g.mediaResumedAtMs = g.mediaLoadedAtMs;
    }
    if (media.state != hal::media::State::Playing) return;
    const uint64_t position = media.positionMs + (uptimeMs() - g.mediaResumedAtMs);
    g.mediaResumedAtMs = uptimeMs();
    if (media.durationMs != 0 && position >= media.durationMs) {
        media.positionMs = media.durationMs;
        media.state = hal::media::State::Ended;
    } else {
        media.positionMs = static_cast<uint32_t>(std::min<uint64_t>(position, UINT32_MAX));
    }
}

}  // namespace

namespace host {

void internal::resetAudio() {
    g = State{};
}

int volume() {
    return g.volume;
}

int activePcmVoices() {
    dropFinishedPcm();
    return static_cast<int>(g.pcmEndMs.size());
}

std::string mediaSource() {
    return g.mediaSource;
}

size_t mediaPlays() {
    return g.mediaPlays;
}

void setMediaDuration(uint32_t durationMs) {
    g.fileDurationMs = durationMs;
    if (!g.mediaSource.empty() && !isStream(g.mediaSource)) g.media.durationMs = durationMs;
}

void setMediaLoadDelay(uint32_t ms) {
    g.loadDelayMs = ms;
}

void failMedia(const std::string& error) {
    settleMedia();
    g.media.state = hal::media::State::Failed;
    g.media.error = error;
}

// As on the device: not heard while a conversation's uplink is on.
void triggerWakeWord() {
    if (g.wakeEnabled && !g.capturing) g.wakePending = true;
}

void pushMicFrame(const std::string& opus) {
    g.micFrames.push_back(opus);
}

size_t playedFrames() {
    return g.playedFrames;
}

}  // namespace host

namespace hal {

namespace audio {

void setVolume(int percent) {
    g.volume = std::clamp(percent, 0, 100);
}

int playPcm(const int16_t* samples, size_t count, bool loop) {
    if (samples == nullptr || count == 0) return 0;
    const int handle = g.nextHandle++;
    g.pcmEndMs[handle] = loop ? kForever : uptimeMs() + count * 1000 / kSampleRate;
    return handle;
}

void stopPcm(int handle) {
    g.pcmEndMs.erase(handle);
}

bool pcmPlaying(int handle) {
    dropFinishedPcm();
    return g.pcmEndMs.count(handle) != 0;
}

}  // namespace audio

namespace media {

void play(const std::string& source) {
    g.media = Status{};
    g.media.state = g.loadDelayMs != 0 ? State::Loading : State::Playing;
    g.media.durationMs = isStream(source) ? 0 : g.fileDurationMs;
    g.mediaSource = source;
    ++g.mediaPlays;
    g.mediaResumedAtMs = uptimeMs();
    g.mediaLoadedAtMs = uptimeMs() + g.loadDelayMs;
}

void pause() {
    settleMedia();
    if (g.media.state == State::Playing) g.media.state = State::Paused;
}

void resume() {
    if (g.media.state != State::Paused) return;
    g.media.state = State::Playing;
    g.mediaResumedAtMs = uptimeMs();
}

void stop() {
    g.media = Status{};
    g.mediaSource.clear();
}

void seek(uint32_t positionMs) {
    settleMedia();
    if (g.media.durationMs == 0) return;
    if (g.media.state != State::Playing && g.media.state != State::Paused) return;
    g.media.positionMs = std::min(positionMs, g.media.durationMs);
}

Status status() {
    settleMedia();
    return g.media;
}

}  // namespace media

namespace voice {

void setWakeWordEnabled(bool enabled) {
    g.wakeEnabled = enabled;
    if (!enabled) g.wakePending = false;
}

bool takeWakeEvent() {
    return std::exchange(g.wakePending, false);
}

bool startSession(int) {
    g.sessionActive = true;
    g.capturing = false;
    g.speakingUntilMs = 0;
    return true;
}

void stopSession() {
    g.sessionActive = false;
    g.capturing = false;
    g.speakingUntilMs = 0;
}

void setCapturing(bool capturing) {
    g.capturing = g.sessionActive && capturing;
}

bool readFrame(std::string& opusOut) {
    if (!g.capturing || g.micFrames.empty()) return false;
    opusOut = std::move(g.micFrames.front());
    g.micFrames.pop_front();
    return true;
}

// Each frame extends the speech by its 60 ms, so speaking() ends with virtual time.
bool playFrame(const void*, size_t) {
    if (!g.sessionActive) return false;
    ++g.playedFrames;
    g.speakingUntilMs = std::max(g.speakingUntilMs, uptimeMs()) + kOpusFrameMs;
    return true;
}

bool speaking() {
    return g.sessionActive && uptimeMs() < g.speakingUntilMs;
}

void flushPlayback() {
    g.speakingUntilMs = 0;
}

float level() {
    if (!g.capturing && !speaking()) return 0.0f;
    // Varies with virtual time, so a waveform drawn from it moves as a voice would.
    const uint32_t step = hal::millis() / 50;
    return 0.15f + 0.8f * static_cast<float>((step * 2654435761u) >> 24) / 255.0f;
}

}  // namespace voice

}  // namespace hal
