// Volume and the music player: MP3 files from /sd/music and internet radio.
// Thread-safe.
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace svc::audio {

enum class Source : uint8_t { None, Library, Radio };
enum class PlayState : uint8_t { Stopped, Loading, Playing, Paused };
enum class Repeat : uint8_t { Off, All, One };

struct Track {
    std::string path;    // "/sd/music/..."
    std::string title;   // from the file name
    std::string artist;  // may be empty
    std::string album;   // subfolder name, empty for files directly in /sd/music
};
// The Music list takes the UI thread 0.1 ms a song to build, as the app opens, and 1 KB of
// PSRAM a song.
inline constexpr size_t kMaxTracks = 1000;
struct Library {
    std::vector<Track> tracks;
    bool cut = false;  // the card holds more than kMaxTracks
};
struct Station {
    std::string name;  // localized
    std::string description;
};
struct NowPlaying {
    Source source = Source::None;
    PlayState state = PlayState::Stopped;
    std::string title;
    std::string subtitle;  // artist, or the station's description
    uint32_t positionMs = 0;
    uint32_t durationMs = 0;  // 0 for radio
    int index = -1;           // track or station
    int count = 0;
    std::string error;        // why playback stopped, empty otherwise
    Repeat repeat = Repeat::Off;
    bool shuffle = false;
};

void begin();
uint32_t version();
NowPlaying snapshot();

int volume();
// Stores and applies the volume. Makes no sound of its own.
void setVolume(int percent);
// Applies the volume while a slider moves, and volume() reports it, without
// storing it: a flash write stalls both cores, and a drag would make one per
// step. The slider calls setVolume(volume()) when the finger lifts.
void adjustVolume(int percent);
// The speaker plays at least this loud, whatever the volume, until set back to
// 0: there is one volume for everything, and music turned all the way down must
// not leave an alarm silent.
void setVolumeFloor(int percent);

// Songs on the card in natural order: loose files first, then each album folder. Never
// null, and shared rather than copied: copying 500 songs took the UI thread 30 ms.
std::shared_ptr<const Library> library();
bool cardPresent();
// Reads the card again in the background; also happens when a card appears.
void rescan();
std::vector<Station> stations();

void playTrack(int index);
void playStation(int index);
// With nothing loaded, play() starts the library, or the last station when the
// card has no music.
void play();
void pause();
void toggle();
void next();
void previous();  // restarts the track when more than 3 s in
void seek(uint32_t positionMs);
void stop();
void setRepeat(Repeat repeat);
void setShuffle(bool shuffle);

// Ringing alarms and assistant conversations take the speaker: playback pauses
// until every interruption has ended, and a play request made meanwhile waits.
void beginInterruption();
void endInterruption();

// File-name handling, exposed for tests.
Track trackFromFileName(const std::string& fileName);      // title and artist only

}  // namespace svc::audio
