// Audio: one output mixer, a media decoder, and the voice path (microphone, wake
// word, Opus). Portable code decides what plays; the platform owns the codec.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace hal {

namespace audio {
inline constexpr int kSampleRate = 48000;  // of PCM handed to playPcm()

// Master volume 0..100, applied to everything.
void setVolume(int percent);

// Short sounds (system sounds, alarms). PCM is 16-bit mono at kSampleRate and must
// stay valid until the voice stops. Mixed over media, which ducks while one plays.
// Returns a handle, 0 on failure.
int playPcm(const int16_t* samples, size_t count, bool loop);
void stopPcm(int handle);
bool pcmPlaying(int handle);
}  // namespace audio

namespace media {
enum class State : uint8_t { Stopped, Loading, Playing, Paused, Ended, Failed };
struct Status {
    State state = State::Stopped;
    uint32_t positionMs = 0;
    uint32_t durationMs = 0;   // 0 for live streams or when unknown
    std::string title;         // from tags or stream metadata, may be empty
    std::string artist;
    std::string error;         // short reason when Failed
};
// Starts playing an MP3 file ("/sd/...") or an http(s) station: an MP3 or AAC
// stream, or an HLS playlist (".m3u8") of MPEG-TS segments. Returns at once;
// follow progress through status(). Replaces whatever was playing.
void play(const std::string& source);
void pause();
void resume();
void stop();
void seek(uint32_t positionMs);  // files only
Status status();                 // changes call hal::wakeUi()
}  // namespace media

namespace voice {
// Wake word ("你好小智") detection on the microphone while enabled, except while a
// conversation's uplink is on (setCapturing).
void setWakeWordEnabled(bool enabled);
// True once after each detection.
bool takeWakeEvent();

// A conversation: microphone to Opus (16 kHz mono, 60 ms frames) and Opus to speaker.
bool startSession(int downlinkSampleRate);
void stopSession();
// Uplink on/off (off while the assistant is speaking).
void setCapturing(bool capturing);
// Pops one encoded microphone frame. Returns false if none is ready.
bool readFrame(std::string& opusOut);
// Queues one Opus frame for playback. Returns false if the queue is full.
bool playFrame(const void* opus, size_t length);
// True while queued speech is still being played.
bool speaking();
void flushPlayback();
// Recent input (while capturing) or output (while speaking) level, 0..1, for the UI.
float level();
}  // namespace voice

}  // namespace hal
