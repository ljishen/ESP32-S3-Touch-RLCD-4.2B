#include <string>

#include "platform/host/host.h"
#include "svc/clock.h"
#include "svc/notify.h"
#include "svc/settings.h"
#include "test.h"

namespace notify = svc::notify;
namespace settings = svc::settings;
namespace key = svc::settings::key;

namespace {

void boot() {
    host::reset();
    settings::begin();
    notify::begin();
}

// Shanghai local time on 2026-12-08.
void setLocalTime(int hour, int minute) {
    host::setWallClock(1796688000 - 8 * 3600 + hour * 3600 + minute * 60);
}

}  // namespace

TEST(notify_banners_queue_in_order) {
    boot();
    notify::Banner banner;
    CHECK(!notify::popBanner(banner));
    const uint32_t before = notify::version();
    notify::post({"bell", "闹钟", "07:00", 6000});
    notify::post({"wifi", "已连接", "home"});
    CHECK(notify::version() != before);
    CHECK_EQ(notify::snapshot().pendingBanners, size_t{2});
    CHECK(notify::popBanner(banner));
    CHECK_EQ(banner.icon, std::string("bell"));
    CHECK_EQ(banner.title, std::string("闹钟"));
    CHECK_EQ(banner.message, std::string("07:00"));
    CHECK_EQ(banner.durationMs, 6000u);
    CHECK(notify::popBanner(banner));
    CHECK_EQ(banner.title, std::string("已连接"));
    CHECK_EQ(banner.durationMs, 4000u);
    CHECK(!notify::popBanner(banner));
}

TEST(notify_keeps_only_the_newest_banners) {
    boot();
    for (int i = 0; i < 12; ++i) notify::post({"info", std::to_string(i), ""});
    CHECK_EQ(notify::snapshot().pendingBanners, size_t{8});
    notify::Banner banner;
    CHECK(notify::popBanner(banner));
    CHECK_EQ(banner.title, std::string("4"));
}

TEST(notify_live_activities) {
    boot();
    CHECK(notify::snapshot().activities.empty());
    notify::setActivity(notify::Activity::Music, "music", "Song A");
    int remaining = 90;
    notify::setActivity(notify::Activity::Timer, "timer", "",
                        [&] { return std::to_string(remaining / 60) + ":" + std::to_string(remaining % 60); });
    notify::Snapshot state = notify::snapshot();
    CHECK_EQ(state.activities.size(), size_t{2});
    CHECK(state.activities[0].kind == notify::Activity::Timer);  // most recent first
    CHECK_EQ(state.activities[0].text, std::string("1:30"));
    CHECK_EQ(state.activities[1].text, std::string("Song A"));
    remaining = 75;
    CHECK_EQ(notify::snapshot().activities[0].text, std::string("1:15"));

    // Replacing keeps the place; one activity per kind.
    uint32_t before = notify::version();
    notify::setActivity(notify::Activity::Music, "music", "Song B");
    CHECK(notify::version() != before);
    state = notify::snapshot();
    CHECK_EQ(state.activities.size(), size_t{2});
    CHECK_EQ(state.activities[1].text, std::string("Song B"));

    notify::clearActivity(notify::Activity::Timer);
    state = notify::snapshot();
    CHECK_EQ(state.activities.size(), size_t{1});
    CHECK(state.activities[0].kind == notify::Activity::Music);
    before = notify::version();
    notify::clearActivity(notify::Activity::Recording);  // not running: nothing changes
    CHECK_EQ(notify::version(), before);
}

TEST(notify_do_not_disturb) {
    boot();
    setLocalTime(23, 0);
    CHECK(!notify::quietNow());
    settings::setBool(key::kDoNotDisturb, true);
    CHECK(notify::quietNow());
    settings::setBool(key::kDoNotDisturb, false);

    // Scheduled 22:00..07:00, across midnight.
    settings::setBool(key::kDndScheduled, true);
    CHECK(notify::quietNow());
    setLocalTime(21, 59);
    CHECK(!notify::quietNow());
    setLocalTime(22, 0);
    CHECK(notify::quietNow());
    setLocalTime(0, 0);
    CHECK(notify::quietNow());
    setLocalTime(6, 59);
    CHECK(notify::quietNow());
    setLocalTime(7, 0);
    CHECK(!notify::quietNow());

    // A window inside one day.
    settings::setInt(key::kDndFromMin, 13 * 60);
    settings::setInt(key::kDndToMin, 14 * 60 + 30);
    setLocalTime(12, 59);
    CHECK(!notify::quietNow());
    setLocalTime(14, 29);
    CHECK(notify::quietNow());
    setLocalTime(14, 30);
    CHECK(!notify::quietNow());

    // The schedule follows the zone setting.
    settings::setString(key::kTimeZone, "Asia/Tokyo");  // 15:30 there
    CHECK(!notify::quietNow());
    setLocalTime(13, 0);  // 14:00 in Tokyo
    CHECK(notify::quietNow());

    // Ending when it starts: all day.
    settings::setInt(key::kDndToMin, 13 * 60);
    setLocalTime(11, 0);  // 12:00 in Tokyo
    CHECK(notify::quietNow());
    setLocalTime(12, 0);
    CHECK(notify::quietNow());
}

TEST(notify_schedule_needs_a_valid_clock) {
    boot();
    settings::setBool(key::kDndScheduled, true);
    settings::setInt(key::kDndFromMin, 0);
    settings::setInt(key::kDndToMin, 24 * 60 - 1);
    CHECK(!notify::quietNow());  // clock unset
    setLocalTime(12, 0);
    CHECK(notify::quietNow());
}
