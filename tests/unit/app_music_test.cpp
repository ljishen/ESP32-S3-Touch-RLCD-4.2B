// The Music app's text and arithmetic, and its status line against the audio service.
#include <string>
#include <vector>

#include "apps/music/format.h"
#include "apps/music/tabs.h"
#include "core/l10n.h"
#include "platform/host/host.h"
#include "sim_run.h"
#include "svc/audio.h"
#include "svc/notify.h"
#include "svc/settings.h"
#include "test.h"

namespace {

using namespace app::music;
namespace audio = svc::audio;

void beginServices() {
    host::reset();
    core::setLanguage(core::Language::Chinese);
    svc::settings::begin();
    svc::notify::begin();
    audio::begin();
}

audio::Track track(const char* title, const char* album) {
    audio::Track t;
    t.title = title;
    t.album = album;
    return t;
}

}  // namespace

TEST(music_clock_text) {
    CHECK_EQ(clockText(0), "0:00");
    CHECK_EQ(clockText(7999), "0:07");
    CHECK_EQ(clockText(205000), "3:25");
    CHECK_EQ(clockText(3599999), "59:59");
    CHECK_EQ(clockText(3723000), "1:02:03");
}

TEST(music_remaining_text_adds_up_to_the_duration) {
    CHECK_EQ(remainingText(0, 180000), "-3:00");
    CHECK_EQ(remainingText(7400, 180000), "-2:53");
    // Whole seconds on both sides: 0:07 and -2:53 make 3:00 however the fractions fall.
    CHECK_EQ(remainingText(7999, 180999), "-2:53");
    CHECK_EQ(remainingText(180000, 180000), "-0:00");
    CHECK_EQ(remainingText(200000, 180000), "-0:00");  // a position past the end
    CHECK_EQ(remainingText(0, 3723000), "-1:02:03");
}

TEST(music_progress_and_scrub_position) {
    CHECK_EQ(progress(0, 0), 0.0f);  // a stream has no length
    CHECK_EQ(progress(5000, 0), 0.0f);
    CHECK_EQ(progress(45000, 180000), 0.25f);
    CHECK_EQ(progress(200000, 180000), 1.0f);
    CHECK_EQ(scrubPosition(0.0f, 180000), 0u);
    CHECK_EQ(scrubPosition(0.5f, 180000), 90000u);
    CHECK_EQ(scrubPosition(1.0f, 180000), 180000u);
    CHECK_EQ(scrubPosition(1.5f, 180000), 180000u);
    CHECK_EQ(scrubPosition(-0.5f, 180000), 0u);
    // Long files keep their precision: no overflow or float rounding to the hour.
    CHECK_EQ(scrubPosition(1.0f, 4000000000u), 4000000000u);
    CHECK_EQ(scrubPosition(progress(90000, 180000), 180000), 90000u);
}

TEST(music_sections_follow_albums) {
    CHECK(sectionsOf({}).empty());
    std::vector<audio::Track> tracks = {track("a", ""), track("b", ""), track("c", "Blue"),
                                        track("d", "夜曲"), track("e", "夜曲")};
    std::vector<Section> sections = sectionsOf(tracks);
    CHECK_EQ(sections.size(), 3u);
    CHECK_EQ(sections[0].album, "");
    CHECK_EQ(sections[0].first, 0);
    CHECK_EQ(sections[0].count, 2);
    CHECK_EQ(sections[1].album, "Blue");
    CHECK_EQ(sections[1].first, 2);
    CHECK_EQ(sections[1].count, 1);
    CHECK_EQ(sections[2].album, "夜曲");
    CHECK_EQ(sections[2].first, 3);
    CHECK_EQ(sections[2].count, 2);
    // A card with albums only has no untitled section.
    CHECK_EQ(sectionsOf({track("x", "One")}).front().album, "One");
}

TEST(music_offers_pause_while_playing_or_loading) {
    CHECK(offersPause(audio::PlayState::Playing));
    CHECK(offersPause(audio::PlayState::Loading));
    CHECK(!offersPause(audio::PlayState::Paused));
    CHECK(!offersPause(audio::PlayState::Stopped));
}

TEST(music_status_line_prefers_error_then_buffering) {
    audio::NowPlaying now;
    now.source = audio::Source::Library;
    now.subtitle = "周杰伦";
    now.state = audio::PlayState::Playing;
    CHECK_EQ(statusLine(now), "周杰伦");
    now.state = audio::PlayState::Loading;
    CHECK_EQ(statusLine(now), "正在载入…");
    now.source = audio::Source::Radio;
    CHECK_EQ(statusLine(now), "正在缓冲…");
    now.state = audio::PlayState::Stopped;
    now.error = "无法播放";
    CHECK_EQ(statusLine(now), "无法播放");
    core::setLanguage(core::Language::English);
    now.error.clear();
    now.state = audio::PlayState::Loading;
    CHECK_EQ(statusLine(now), "Buffering…");
    core::setLanguage(core::Language::Chinese);
}

TEST(music_status_line_follows_a_station_through_buffering_and_failure) {
    beginServices();
    runFor(50);
    host::setMediaLoadDelay(2000);
    audio::playStation(3);  // the last station
    runFor(300);
    audio::NowPlaying now = audio::snapshot();
    CHECK(now.state == audio::PlayState::Loading);
    CHECK_EQ(statusLine(now), "正在缓冲…");
    runFor(2000);
    now = audio::snapshot();
    CHECK(now.state == audio::PlayState::Playing);
    CHECK_EQ(statusLine(now), now.subtitle);
    CHECK(!now.subtitle.empty());
    host::failMedia("");
    runFor(500);
    now = audio::snapshot();
    CHECK(now.state == audio::PlayState::Stopped);
    CHECK_EQ(statusLine(now), "无法播放");
}

TEST(music_current_changes_only_with_what_a_list_shows) {
    audio::NowPlaying now;
    now.source = audio::Source::Library;
    now.state = audio::PlayState::Playing;
    now.index = 2;
    Current before = Current::of(now);
    now.positionMs = 5000;  // time passing redraws no row
    now.title = "tagged";
    CHECK(Current::of(now) == before);
    now.state = audio::PlayState::Paused;
    CHECK(!(Current::of(now) == before));
    now.state = audio::PlayState::Playing;
    now.index = 3;
    CHECK(!(Current::of(now) == before));
    now.index = 2;
    now.error = "x";
    CHECK(!(Current::of(now) == before));
}
