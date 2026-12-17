#include <algorithm>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>

#include "core/collation.h"
#include "hal/storage.h"
#include "platform/host/host.h"
#include "svc/audio.h"
#include "svc/notify.h"
#include "svc/settings.h"
#include "sys/runtime.h"
#include "test.h"

namespace {

namespace audio = svc::audio;
using audio::PlayState;
using audio::Source;

void run(uint32_t ms) {
    sys::runPending();
    while (ms > 0) {
        const uint32_t step = std::max<uint32_t>(1, std::min(ms, sys::nextTimerDelayMs()));
        host::advance(step);
        ms -= step;
        sys::runPending();
    }
}

void addFile(const std::string& virtualPath) {
    const std::filesystem::path real = hal::fs::path(virtualPath);
    std::error_code ec;
    std::filesystem::create_directories(real.parent_path(), ec);
    std::ofstream(real) << "mp3";
}

// A fresh device with the given files in /sd/music.
void boot(std::initializer_list<const char*> files) {
    host::reset();
    for (const char* file : files) addFile(std::string("/sd/music/") + file);
    svc::settings::begin();
    svc::notify::begin();
    audio::begin();
    run(0);
}

std::string playing() {
    const std::string source = host::mediaSource();
    return source.rfind("/sd/music/", 0) == 0 ? source.substr(10) : source;
}

bool hasMusicActivity(std::string* text = nullptr) {
    for (const svc::notify::LiveActivity& a : svc::notify::snapshot().activities) {
        if (a.kind != svc::notify::Activity::Music) continue;
        if (text != nullptr) *text = a.text;
        return true;
    }
    return false;
}

}  // namespace

TEST(audio_natural_order) {
    const char* sorted[] = {"1.mp3", "2 b.mp3", "02 c.mp3", "10.mp3", "a1.mp3", "A2.mp3", "a10.mp3", "a10b.mp3", "b.mp3", "中文.mp3"};
    for (size_t i = 0; i + 1 < std::size(sorted); ++i) {
        CHECK(core::collation::naturalLess(sorted[i], sorted[i + 1]));
        CHECK(!core::collation::naturalLess(sorted[i + 1], sorted[i]));
    }
    CHECK(!core::collation::naturalLess("same", "same"));
    CHECK(core::collation::naturalLess("Same", "same") != core::collation::naturalLess("same", "Same"));  // equal apart from case
    CHECK(core::collation::naturalLess("track9", "track100000000000000000000"));  // longer than any integer
}

TEST(audio_titles_from_file_names) {
    struct Row {
        const char* file;
        const char* artist;
        const char* title;
    };
    const Row rows[] = {
        {"01 - Artist - Title.mp3", "Artist", "Title"},
        {"Artist - Title.MP3", "Artist", "Title"},
        {"Title.mp3", "", "Title"},
        {"01. Title.mp3", "", "Title"},
        {"1-Title.mp3", "", "Title"},
        {"07 Title With Words.mp3", "", "Title With Words"},
        {"03_周杰伦_-_晴天.mp3", "周杰伦", "晴天"},
        {"my_favourite_song.mp3", "", "my favourite song"},
        {"99 Luftballons.mp3", "", "99 Luftballons"},
        {"1999.mp3", "", "1999"},
        {"12.mp3", "", "12"},
        {"2 - Queen - Don't Stop Me Now - Live.mp3", "Queen", "Don't Stop Me Now - Live"},
        {"  Spaced  .mp3", "", "Spaced"},
    };
    for (const Row& row : rows) {
        const audio::Track track = audio::trackFromFileName(row.file);
        CHECK_EQ(track.artist, std::string(row.artist));
        CHECK_EQ(track.title, std::string(row.title));
    }
}

TEST(audio_library_scan) {
    boot({"10 - Ten.mp3", "2 - Two.MP3", "1 - One.mp3", "notes.txt", "cover.jpg", "Album B/02 Second.mp3",
          "Album B/01 First.mp3", "Album A/Song.mp3", "Album A/deeper/Hidden.mp3", ".trash/Gone.mp3"});
    CHECK(audio::cardPresent());
    const std::vector<audio::Track> tracks = audio::library()->tracks;
    const char* expected[][3] = {{"1 - One.mp3", "One", ""},       {"2 - Two.MP3", "Two", ""},
                                 {"10 - Ten.mp3", "Ten", ""},      {"Album A/Song.mp3", "Song", "Album A"},
                                 {"Album B/01 First.mp3", "First", "Album B"},
                                 {"Album B/02 Second.mp3", "Second", "Album B"}};
    CHECK_EQ(tracks.size(), std::size(expected));
    for (size_t i = 0; i < tracks.size() && i < std::size(expected); ++i) {
        CHECK_EQ(tracks[i].path, std::string("/sd/music/") + expected[i][0]);
        CHECK_EQ(tracks[i].title, std::string(expected[i][1]));
        CHECK_EQ(tracks[i].album, std::string(expected[i][2]));
    }

    // Rescan on request picks up new files; a card that goes or comes is noticed.
    addFile("/sd/music/3 - Three.mp3");
    const uint32_t before = audio::version();
    audio::rescan();
    run(0);
    CHECK_EQ(audio::library()->tracks.size(), 7u);
    CHECK(audio::version() != before);
    host::setSdPresent(false);
    run(11000);
    CHECK(!audio::cardPresent());
    CHECK(audio::library()->tracks.empty());
    host::setSdPresent(true);
    run(11000);
    CHECK(audio::cardPresent());
    CHECK_EQ(audio::library()->tracks.size(), 7u);
}

TEST(audio_library_is_cut_at_its_limit) {
    boot({"Zoo/Last.mp3"});
    for (size_t i = 1; i < audio::kMaxTracks; ++i) addFile("/sd/music/" + std::to_string(i) + ".mp3");
    audio::rescan();
    run(0);
    CHECK_EQ(audio::library()->tracks.size(), audio::kMaxTracks);
    CHECK(!audio::library()->cut);  // exactly full
    addFile("/sd/music/0.mp3");
    audio::rescan();
    run(0);
    CHECK_EQ(audio::library()->tracks.size(), audio::kMaxTracks);
    CHECK(audio::library()->cut);
    CHECK_EQ(audio::library()->tracks.front().title, std::string("0"));
    CHECK_EQ(audio::library()->tracks.back().album, std::string(""));  // the album's song is the one left out
}

TEST(audio_no_card) {
    host::reset();
    host::setSdPresent(false);
    svc::settings::begin();
    svc::notify::begin();
    audio::begin();
    CHECK(!audio::cardPresent());
    CHECK(audio::library()->tracks.empty());
    audio::playTrack(0);
    CHECK(audio::snapshot().source == Source::None);
    // With no music, play falls back to the last radio station.
    svc::settings::setInt(svc::settings::key::kLastStation, 3);
    audio::toggle();
    CHECK(audio::snapshot().source == Source::Radio);
    CHECK_EQ(audio::snapshot().index, 3);
}

TEST(audio_volume) {
    boot({});
    CHECK_EQ(host::volume(), 60);  // the default is applied at start
    audio::setVolume(30);
    CHECK_EQ(host::volume(), 30);
    CHECK_EQ(audio::volume(), 30);
    CHECK_EQ(host::activePcmVoices(), 0);  // changing it makes no sound
    audio::setVolume(140);
    CHECK_EQ(audio::volume(), 100);
    audio::setVolume(-5);
    CHECK_EQ(host::volume(), 0);
    audio::begin();
    CHECK_EQ(host::volume(), 0);  // remembered
}

TEST(audio_volume_adjusted_by_a_slider_is_stored_on_release) {
    boot({});
    audio::setVolume(30);
    uint32_t before = audio::version();
    audio::adjustVolume(45);
    CHECK_EQ(host::volume(), 45);  // heard at once
    CHECK_EQ(audio::volume(), 45);
    CHECK(audio::version() != before);
    CHECK_EQ(svc::settings::getInt(svc::settings::key::kVolume), 30);  // not written while it moves
    audio::adjustVolume(200);
    CHECK_EQ(audio::volume(), 100);
    audio::setVolumeFloor(20);
    audio::adjustVolume(5);
    CHECK_EQ(host::volume(), 20);  // the floor still holds
    audio::setVolumeFloor(0);
    CHECK_EQ(host::volume(), 5);
    audio::setVolume(audio::volume());  // the finger lifts
    CHECK_EQ(svc::settings::getInt(svc::settings::key::kVolume), 5);
    audio::adjustVolume(70);
    audio::begin();  // a restart before the release keeps the stored volume
    CHECK_EQ(audio::volume(), 5);
}

TEST(audio_tracks_advance_and_stop_at_the_end) {
    boot({"a.mp3", "b - c.mp3", "c.mp3"});
    host::setMediaDuration(10000);
    audio::playTrack(0);
    run(300);
    audio::NowPlaying now = audio::snapshot();
    CHECK(now.source == Source::Library);
    CHECK(now.state == PlayState::Playing);
    CHECK_EQ(now.title, std::string("a"));
    CHECK_EQ(now.index, 0);
    CHECK_EQ(now.count, 3);
    CHECK_EQ(now.durationMs, 10000u);
    CHECK_EQ(now.positionMs, 300u);
    std::string activity;
    CHECK(hasMusicActivity(&activity));
    CHECK_EQ(activity, std::string("a"));

    run(10000);
    CHECK_EQ(playing(), std::string("b - c.mp3"));
    now = audio::snapshot();
    CHECK_EQ(now.title, std::string("c"));
    CHECK_EQ(now.subtitle, std::string("b"));
    CHECK_EQ(now.index, 1);
    run(10300);
    CHECK_EQ(playing(), std::string("c.mp3"));
    run(10300);
    now = audio::snapshot();
    CHECK(now.state == PlayState::Stopped);
    CHECK_EQ(now.index, 2);
    CHECK_EQ(now.error, std::string(""));
    CHECK_EQ(playing(), std::string(""));
    CHECK(!hasMusicActivity());
    // Nothing keeps the device awake once the music is over.
    CHECK(sys::nextTimerDelayMs() > 1000);
}

TEST(audio_repeat_modes) {
    boot({"a.mp3", "b.mp3"});
    host::setMediaDuration(5000);
    audio::setRepeat(audio::Repeat::All);
    audio::playTrack(1);
    run(5300);
    CHECK_EQ(playing(), std::string("a.mp3"));  // wrapped
    audio::setRepeat(audio::Repeat::One);
    run(5300);
    CHECK_EQ(playing(), std::string("a.mp3"));
    CHECK(audio::snapshot().positionMs < 1000);
    CHECK(audio::snapshot().repeat == audio::Repeat::One);
    // Next still moves on by hand.
    audio::next();
    CHECK_EQ(playing(), std::string("b.mp3"));
}

TEST(audio_shuffle_plays_every_track_once) {
    boot({"1.mp3", "2.mp3", "3.mp3", "4.mp3", "5.mp3", "6.mp3", "7.mp3", "8.mp3"});
    host::setMediaDuration(1000);
    audio::setShuffle(true);
    audio::playTrack(3);
    CHECK_EQ(playing(), std::string("4.mp3"));
    std::set<std::string> heard = {playing()};
    for (int i = 0; i < 7; ++i) {
        run(1300);
        CHECK(heard.insert(playing()).second);
    }
    CHECK_EQ(heard.size(), 8u);
    run(1300);
    CHECK(audio::snapshot().state == PlayState::Stopped);  // repeat is off

    // Turning shuffle on mid-song keeps the song and still covers the rest once.
    audio::setShuffle(false);
    audio::playTrack(6);
    audio::setShuffle(true);
    heard = {playing()};
    for (int i = 0; i < 7; ++i) {
        audio::next();
        CHECK(heard.insert(playing()).second);
    }
    audio::setShuffle(false);
    audio::playTrack(2);
    audio::next();
    CHECK_EQ(playing(), std::string("4.mp3"));  // back in order
}

TEST(audio_previous_restarts_or_goes_back) {
    boot({"a.mp3", "b.mp3", "c.mp3"});
    audio::playTrack(1);
    run(5000);
    audio::previous();
    CHECK_EQ(playing(), std::string("b.mp3"));
    CHECK(audio::snapshot().positionMs < 100);
    run(2000);
    audio::previous();
    CHECK_EQ(playing(), std::string("a.mp3"));
    audio::previous();
    CHECK_EQ(playing(), std::string("c.mp3"));  // wraps by hand
    audio::seek(60000);
    CHECK_EQ(audio::snapshot().positionMs, 60000u);
}

TEST(audio_failed_track_is_skipped_once) {
    boot({"a.mp3", "b.mp3", "c.mp3"});
    audio::playTrack(0);
    run(300);
    host::failMedia("decode error");
    run(300);
    CHECK_EQ(playing(), std::string("b.mp3"));
    CHECK_EQ(audio::snapshot().error, std::string(""));
    CHECK(audio::snapshot().state == PlayState::Playing);
    // A track that played in between resets the allowance.
    run(600);
    host::failMedia("decode error");
    run(600);
    CHECK_EQ(playing(), std::string("c.mp3"));
    // With repeat off a failed last track ends the music as a finished one does, and says why.
    host::failMedia("decode error");
    run(300);
    CHECK(audio::snapshot().state == PlayState::Stopped);
    CHECK_EQ(audio::snapshot().error, std::string("decode error"));
    // With repeat it goes on from the top. Two failures in a row: stop and say why.
    audio::setRepeat(audio::Repeat::All);
    audio::playTrack(2);
    run(300);
    host::failMedia("decode error");
    host::advance(250);
    sys::runPending();
    CHECK_EQ(playing(), std::string("a.mp3"));
    host::failMedia("card removed");
    run(300);
    const audio::NowPlaying now = audio::snapshot();
    CHECK(now.state == PlayState::Stopped);
    CHECK_EQ(now.error, std::string("card removed"));
    CHECK_EQ(playing(), std::string(""));
    audio::toggle();
    CHECK_EQ(audio::snapshot().error, std::string(""));
    CHECK(audio::snapshot().state == PlayState::Playing);
}

TEST(audio_radio_stations) {
    boot({});
    const std::vector<audio::Station> stations = audio::stations();
    CHECK_EQ(stations.size(), 10u);
    CHECK_EQ(stations[0].name, std::string("中国之声"));
    CHECK_EQ(stations[9].name, std::string("BBC World Service"));
    for (const audio::Station& s : stations) CHECK(!s.description.empty());

    audio::playStation(1);
    CHECK_EQ(host::mediaSource(), std::string("http://ngcdn001.cnr.cn/live/jjzs/index.m3u8"));
    CHECK_EQ(svc::settings::getInt(svc::settings::key::kLastStation), 1);
    run(300);
    audio::NowPlaying now = audio::snapshot();
    CHECK(now.source == Source::Radio);
    CHECK_EQ(now.title, std::string("经济之声"));
    CHECK_EQ(now.count, 10);
    CHECK_EQ(now.durationMs, 0u);
    // A station that fails stops, with the reason; trying again starts it anew.
    host::failMedia("timeout");
    run(300);
    now = audio::snapshot();
    CHECK(now.state == PlayState::Stopped);
    CHECK_EQ(now.error, std::string("timeout"));
    audio::toggle();
    CHECK_EQ(host::mediaSource(), std::string("http://ngcdn001.cnr.cn/live/jjzs/index.m3u8"));
    CHECK(audio::snapshot().state == PlayState::Playing);
    host::failMedia("");
    run(300);
    CHECK(audio::snapshot().state == PlayState::Stopped);
    CHECK(!audio::snapshot().error.empty());

    audio::playStation(9);
    audio::next();
    CHECK_EQ(audio::snapshot().index, 0);
    audio::previous();
    CHECK_EQ(audio::snapshot().index, 9);
    audio::playStation(10);
    CHECK_EQ(audio::snapshot().index, 9);
}

TEST(audio_toggle_pauses_and_resumes) {
    boot({"a.mp3"});
    audio::toggle();  // nothing loaded: starts the library
    CHECK_EQ(playing(), std::string("a.mp3"));
    run(2000);
    audio::toggle();
    CHECK(audio::snapshot().state == PlayState::Paused);
    run(5000);
    CHECK_EQ(audio::snapshot().positionMs, 2000u);
    CHECK(!hasMusicActivity());
    CHECK(sys::nextTimerDelayMs() > 1000);  // a paused player is not polled
    audio::toggle();
    run(1000);
    CHECK(audio::snapshot().state == PlayState::Playing);
    CHECK_EQ(audio::snapshot().positionMs, 3000u);
    CHECK(hasMusicActivity());
    audio::stop();
    CHECK(audio::snapshot().state == PlayState::Stopped);
}

TEST(audio_interruptions_pause_and_give_back) {
    boot({"a.mp3", "b.mp3"});
    audio::playTrack(0);
    run(2000);
    audio::beginInterruption();
    audio::beginInterruption();  // an alarm during a conversation
    CHECK(audio::snapshot().state == PlayState::Paused);
    run(5000);
    audio::endInterruption();
    CHECK(audio::snapshot().state == PlayState::Paused);
    audio::endInterruption();
    run(1000);
    CHECK(audio::snapshot().state == PlayState::Playing);
    CHECK_EQ(audio::snapshot().positionMs, 3000u);

    // Paused by the user beforehand: stays paused.
    audio::pause();
    audio::beginInterruption();
    audio::endInterruption();
    CHECK(audio::snapshot().state == PlayState::Paused);

    // Asked to play during the interruption: starts when it ends.
    audio::beginInterruption();
    audio::playTrack(1);
    CHECK_EQ(playing(), std::string(""));
    CHECK_EQ(audio::snapshot().title, std::string("b"));
    audio::endInterruption();
    CHECK_EQ(playing(), std::string("b.mp3"));

    // Paused during the interruption: does not come back.
    audio::beginInterruption();
    audio::pause();
    audio::endInterruption();
    run(500);
    CHECK(audio::snapshot().state == PlayState::Paused);
    audio::endInterruption();  // unbalanced calls are ignored
    audio::play();
    CHECK(audio::snapshot().state == PlayState::Playing);
}

TEST(audio_follows_the_playing_song_across_a_rescan) {
    boot({"b.mp3", "c.mp3"});
    audio::playTrack(1);
    addFile("/sd/music/a.mp3");
    audio::rescan();
    run(0);
    CHECK_EQ(audio::snapshot().index, 2);
    CHECK_EQ(playing(), std::string("c.mp3"));
    std::error_code ec;
    std::filesystem::remove(hal::fs::path("/sd/music/c.mp3"), ec);
    audio::rescan();
    run(0);
    CHECK(audio::snapshot().source == Source::None);
    CHECK_EQ(playing(), std::string(""));
}
