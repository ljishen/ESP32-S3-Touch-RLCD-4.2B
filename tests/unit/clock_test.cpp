#include <string>

#include "core/l10n.h"
#include "hal/device.h"
#include "hal/net.h"
#include "hal/storage.h"
#include "platform/host/host.h"
#include "sim_run.h"
#include "svc/clock.h"
#include "svc/settings.h"
#include "sys/runtime.h"
#include "test.h"

namespace clk = svc::clock;
namespace settings = svc::settings;
namespace key = svc::settings::key;

namespace {

// 2026-12-08 13:04:50 UTC = 21:04:50 in Shanghai.
constexpr int64_t kNow = 1796688000 + 13 * 3600 + 4 * 60 + 50;

void boot() {
    host::reset();
    settings::begin();
}

// A cold start with an RTC this firmware has written: the time `utc`, in UTC.
void bootWithRtc(int64_t utc, bool valid) {
    boot();
    hal::kv::setInt("clock", "rtc_utc", 1);
    host::setRtc(utc, valid);
}

void goOnline() {
    host::setNetworks({{"home", "secret", -50}});
    hal::wifi::setEnabled(true);
    hal::wifi::join("home", "secret");
    host::advance(1000);
}

}  // namespace

TEST(clock_starts_from_the_rtc) {
    boot();
    clk::begin();
    CHECK_EQ(clk::now(), int64_t{0});
    CHECK(!clk::valid());
    CHECK(!clk::snapshot().valid);

    bootWithRtc(kNow, true);
    clk::begin();
    CHECK_EQ(clk::now(), kNow);
    CHECK(clk::valid());
    CHECK(clk::snapshot().valid);

    bootWithRtc(kNow, false);  // lost power
    clk::begin();
    CHECK(!clk::valid());

    bootWithRtc(kNow, true);
    host::setWallClock(kNow + 500);  // already set: the RTC does not override it
    clk::begin();
    CHECK_EQ(clk::now(), kNow + 500);

    bootWithRtc(946684800, true);  // year 2000: the RTC was never set
    clk::begin();
    CHECK(!clk::valid());
}

TEST(clock_reads_an_older_firmwares_rtc_as_local_time_once) {
    // The earlier LVGL firmware (v2, v3) left the local time in the RTC: 21:04:50 in Shanghai.
    boot();
    host::setRtc(kNow + 8 * 3600, true);
    clk::begin();
    CHECK_EQ(clk::now(), kNow);
    int64_t rtc = 0, flag = 0;
    CHECK(hal::rtc::read(rtc));
    CHECK_EQ(rtc, kNow);  // rewritten as UTC
    CHECK(hal::kv::getInt("clock", "rtc_utc", flag));
    CHECK_EQ(flag, int64_t{1});

    // In the zone that is set, with its daylight time: 08:00 in New York in July.
    boot();
    settings::setString(key::kTimeZone, "America/New_York");
    host::setRtc(1783512000 - 4 * 3600, true);
    clk::begin();
    CHECK_EQ(clk::now(), int64_t{1783512000});

    // The clock ran through the restart into this firmware: it replaces the RTC's.
    boot();
    host::setRtc(kNow + 8 * 3600, true);
    host::setWallClock(kNow);
    clk::begin();
    CHECK_EQ(clk::now(), kNow);
    CHECK(hal::rtc::read(rtc));
    CHECK_EQ(rtc, kNow);
    CHECK(hal::kv::getInt("clock", "rtc_utc", flag));

    // Any later write marks it too: setting the time by hand, or from the network.
    boot();
    clk::begin();
    CHECK(!hal::kv::getInt("clock", "rtc_utc", flag));
    clk::setManual({2026, 12, 8, 21, 4, 50, 0});
    CHECK(hal::kv::getInt("clock", "rtc_utc", flag));
}

TEST(clock_local_time_and_text) {
    boot();
    host::setWallClock(kNow);
    clk::begin();
    CHECK_EQ(core::isoDateTime(clk::local()), std::string("2026-12-08T21:04:50"));
    CHECK_EQ(clk::utcOffsetSeconds(), 8 * 3600);
    CHECK_EQ(clk::timeText(), std::string("21:04"));
    CHECK_EQ(clk::dateText(), std::string("12月8日 星期二"));

    settings::setBool(key::kTime24h, false);
    CHECK_EQ(clk::timeText(), std::string("9:04"));

    settings::setString(key::kTimeZone, "America/New_York");
    settings::setString(key::kLanguage, "en");
    CHECK_EQ(std::string(clk::zone().id), std::string("America/New_York"));
    CHECK_EQ(clk::timeText(), std::string("8:04"));
    CHECK_EQ(clk::dateText(), std::string("Tue, Dec 8"));
    // Daylight time applies to the instant asked about, not to now.
    CHECK_EQ(core::isoDateTime(clk::toLocal(1783512000)), std::string("2026-07-08T08:00:00"));
    settings::setString(key::kLanguage, "zh");
}

TEST(clock_set_manually) {
    boot();
    clk::begin();
    const uint32_t before = clk::version();
    clk::setManual({2026, 12, 8, 21, 4, 50, 0});
    CHECK_EQ(clk::now(), kNow);
    CHECK(clk::version() != before);
    int64_t rtc = 0;
    CHECK(hal::rtc::read(rtc));
    CHECK_EQ(rtc, kNow);

    // In a zone with daylight time the offset of the date being set applies.
    settings::setString(key::kTimeZone, "Europe/Paris");
    clk::setManual({2026, 7, 1, 12, 0, 0, 0});
    CHECK_EQ(core::isoDateTime(core::toCivil(clk::now())), std::string("2026-07-01T10:00:00"));
    CHECK_EQ(core::isoDateTime(clk::local()), std::string("2026-07-01T12:00:00"));
}

TEST(clock_syncs_from_the_network) {
    boot();
    clk::begin();
    clk::syncFromNetwork();  // offline
    CHECK(clk::snapshot().lastSyncFailed);
    CHECK(!clk::snapshot().syncing);
    CHECK(!clk::valid());

    goOnline();
    host::setSntpTime(kNow, true);
    const uint32_t before = clk::version();
    clk::syncFromNetwork();
    CHECK_EQ(clk::now(), kNow);
    CHECK(clk::version() != before);
    const clk::Snapshot state = clk::snapshot();
    CHECK(state.valid);
    CHECK(!state.lastSyncFailed);
    CHECK_EQ(state.lastSyncUtc, kNow);
    int64_t rtc = 0;
    CHECK(hal::rtc::read(rtc));
    CHECK_EQ(rtc, kNow);

    host::setSntpTime(0, false);
    clk::syncFromNetwork();
    CHECK(clk::snapshot().lastSyncFailed);
    CHECK_EQ(clk::snapshot().lastSyncUtc, kNow);
    CHECK(clk::valid());

    // A failed sync is tried again five minutes later, not the next day.
    host::setSntpTime(kNow + 3600, true);
    runFor(5 * 60 * 1000);
    CHECK(!clk::snapshot().lastSyncFailed);
    CHECK(clk::snapshot().lastSyncUtc >= kNow + 3600);
}

TEST(clock_syncs_when_the_network_comes_up_and_daily) {
    boot();
    clk::begin();
    goOnline();
    host::setSntpTime(kNow, true);
    settings::setBool(key::kTimeAuto, false);
    clk::onNetworkUp();
    CHECK(!clk::valid());
    settings::setBool(key::kTimeAuto, true);
    clk::onNetworkUp();
    CHECK(clk::valid());
    const int64_t first = clk::snapshot().lastSyncUtc;

    // The device clock drifts; the sync 24 h after boot (one second of which went
    // into joining the network) pulls it back.
    host::setWallClock(clk::now() + 30);
    runFor(24 * 3600 * 1000 - 2000);
    CHECK_EQ(clk::snapshot().lastSyncUtc, first);
    runFor(1000);
    CHECK_EQ(clk::snapshot().lastSyncUtc, first + 24 * 3600 - 1);
    CHECK_EQ(clk::now(), first + 24 * 3600 - 1);
}

TEST(clock_minute_tick_changes_with_the_displayed_minute) {
    boot();
    host::setWallClock(kNow);  // 21:04:50
    clk::begin();
    const uint32_t tick = clk::minuteTick();
    const std::string shown = clk::timeText();
    // The UI loop is woken at the boundary, not before.
    CHECK_EQ(sys::nextTimerDelayMs(), 10000u);
    runFor(9000);
    CHECK_EQ(clk::minuteTick(), tick);
    CHECK_EQ(clk::timeText(), shown);
    runFor(1000);
    CHECK_EQ(clk::minuteTick(), tick + 1);
    CHECK_EQ(clk::timeText(), std::string("21:05"));
    CHECK_EQ(sys::nextTimerDelayMs(), 60000u);
    runFor(59000);
    CHECK_EQ(clk::minuteTick(), tick + 1);
    runFor(1000);
    CHECK_EQ(clk::minuteTick(), tick + 2);

    // Setting the clock moves the tick and re-aims the wake-up.
    clk::setManual({2026, 12, 8, 7, 30, 45, 0});
    CHECK(clk::minuteTick() != tick + 2);
    sys::runPending();
    CHECK_EQ(sys::nextTimerDelayMs(), 15000u);
    // A zone with a 30-minute offset shows another minute: the tick differs.
    const uint32_t shanghai = clk::minuteTick();
    settings::setString(key::kTimeZone, "Asia/Kolkata");
    CHECK(clk::minuteTick() != shanghai);
}

// The wait for the next minute counts the part of the second already gone.
TEST(clock_minute_turns_on_time) {
    boot();
    hal::clock::set(kNow);  // 10 s before the minute
    host::advance(700);
    clk::begin();
    CHECK_EQ(sys::nextTimerDelayMs(), 9300u);
}
