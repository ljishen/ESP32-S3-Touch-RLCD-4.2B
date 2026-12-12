#include <algorithm>
#include <string>

#include "core/datetime.h"
#include "core/l10n.h"
#include "hal/device.h"
#include "hal/storage.h"
#include "platform/host/host.h"
#include "svc/alarms.h"
#include "svc/assistant.h"
#include "svc/audio.h"
#include "svc/clock.h"
#include "svc/network.h"
#include "svc/notify.h"
#include "svc/settings.h"
#include "sys/runtime.h"
#include "test.h"

namespace {

namespace alarms = svc::alarms;
namespace key = svc::settings::key;
using alarms::Alarm;
using alarms::TimerState;
using core::DateTime;

constexpr uint8_t kWeekdays = 0x1F, kSunday = 0x40, kTuesday = 0x02, kEveryDay = 0x7F;

void run(uint32_t ms) {
    sys::runPending();
    while (ms > 0) {
        const uint32_t step = std::max<uint32_t>(1, std::min(ms, sys::nextTimerDelayMs()));
        host::advance(step);
        ms -= step;
        sys::runPending();
    }
}

// Sets the wall clock to a civil time in Shanghai (UTC+8, the default zone).
void setLocal(int year, int month, int day, int hour, int minute, int second) {
    host::setWallClock(core::fromCivil({year, month, day, hour, minute, second, 0}, 8 * 3600));
}

void begin() {
    svc::settings::begin();
    svc::clock::begin();
    svc::notify::begin();
    svc::network::begin();
    svc::audio::begin();
    svc::assistant::begin();
    alarms::begin();
    run(0);
}

// Powers on at 2026-12-08 (a Tuesday) at the given local time.
void boot(int hour, int minute, int second) {
    host::reset();
    setLocal(2026, 12, 8, hour, minute, second);
    begin();
}

int addAlarm(int hour, int minute, uint8_t repeat = 0, bool snooze = true, const char* label = "") {
    Alarm a;
    a.hour = hour;
    a.minute = minute;
    a.repeat = repeat;
    a.snooze = snooze;
    a.label = label;
    const int id = alarms::add(a);
    run(0);
    return id;
}

// Stops what rings and returns what rings next, without waiting for a later check.
alarms::Ringing stopAndNext() {
    alarms::stopRinging();
    run(100);
    return alarms::ringing();
}

std::string fire(int hour, int minute, uint8_t repeat, const char* nowIso) {
    Alarm a;
    a.hour = hour;
    a.minute = minute;
    a.repeat = repeat;
    DateTime now;
    CHECK(core::parseIso(nowIso, now));
    return core::isoDateTime(alarms::nextFire(a, now));
}

bool hasTimerActivity(std::string* text = nullptr) {
    for (const svc::notify::LiveActivity& a : svc::notify::snapshot().activities) {
        if (a.kind != svc::notify::Activity::Timer) continue;
        if (text != nullptr) *text = a.text;
        return true;
    }
    return false;
}

// Whether anything started to sound during the next `ms`.
bool soundWithin(uint32_t ms) {
    bool heard = false;
    for (uint32_t t = 0; t < ms; t += 100) {
        run(100);
        heard = heard || host::activePcmVoices() > 0;
    }
    return heard;
}

}  // namespace

TEST(alarms_next_fire_table) {
    struct Row {
        int hour, minute;
        uint8_t repeat;
        const char* now;
        const char* expected;
    };
    const Row rows[] = {
        // Once: today if still ahead (the exact second counts), else tomorrow.
        {7, 30, 0, "2026-12-08T06:00:00", "2026-12-08T07:30:00"},
        {7, 30, 0, "2026-12-08T07:30:00", "2026-12-08T07:30:00"},
        {7, 30, 0, "2026-12-08T07:30:01", "2026-12-09T07:30:00"},
        {0, 0, 0, "2026-12-08T23:59:59", "2026-12-09T00:00:00"},
        // Month and year ends, leap day.
        {6, 0, 0, "2026-12-31T23:00:00", "2027-01-01T06:00:00"},
        {6, 0, 0, "2027-02-28T06:00:01", "2027-03-01T06:00:00"},
        {6, 0, 0, "2028-02-28T06:00:01", "2028-02-29T06:00:00"},
        {6, 0, kEveryDay, "2026-11-30T12:00:00", "2026-12-01T06:00:00"},
        // Weekdays only: Friday morning passed, so Monday across the weekend.
        {7, 0, kWeekdays, "2026-12-11T08:00:00", "2026-12-14T07:00:00"},
        {7, 0, kWeekdays, "2026-12-11T06:00:00", "2026-12-11T07:00:00"},
        {7, 0, kWeekdays, "2026-12-12T00:00:00", "2026-12-14T07:00:00"},
        // Sunday only: the week boundary (Sunday is the last bit, Monday the first).
        {8, 0, kSunday, "2026-12-13T07:00:00", "2026-12-13T08:00:00"},
        {8, 0, kSunday, "2026-12-13T09:00:00", "2026-12-20T08:00:00"},
        {8, 0, kSunday, "2026-12-14T00:00:00", "2026-12-20T08:00:00"},
        // Only today's weekday and already passed: a full week later, over the new year.
        {9, 0, kTuesday, "2026-12-29T09:00:01", "2027-01-05T09:00:00"},
    };
    for (const Row& row : rows) CHECK_EQ(fire(row.hour, row.minute, row.repeat, row.now), std::string(row.expected));
    Alarm a;
    a.repeat = kSunday;
    DateTime now;
    core::parseIso("2026-12-14T00:00:00", now);
    CHECK_EQ(alarms::nextFire(a, now).weekday, 0);
}

TEST(alarms_one_shot_rings_then_disables_itself) {
    boot(7, 29, 50);
    const int id = addAlarm(7, 30, 0, true, "Wake up");
    CHECK(id > 0);
    run(9000);
    CHECK(!alarms::ringing().active);
    run(2000);
    const alarms::Ringing ring = alarms::ringing();
    CHECK(ring.active);
    CHECK(ring.kind == alarms::RingKind::Alarm);
    CHECK_EQ(ring.label, std::string("Wake up"));
    CHECK_EQ(ring.time, std::string("07:30"));
    CHECK(ring.canSnooze);
    CHECK_EQ(host::activePcmVoices(), 1);
    CHECK(!alarms::snapshot().alarms[0].enabled);
    alarms::stopRinging();
    CHECK(!alarms::ringing().active);
    CHECK_EQ(host::activePcmVoices(), 0);
    run(24 * 3600 * 1000);
    CHECK(!alarms::ringing().active);  // once means once
}

TEST(alarms_ring_through_do_not_disturb) {
    boot(7, 29, 50);
    svc::settings::setBool(key::kDoNotDisturb, true);
    addAlarm(7, 30);
    run(11000);
    CHECK(alarms::ringing().active);
    CHECK_EQ(host::activePcmVoices(), 1);
}

TEST(alarms_ring_audibly_at_the_lowest_volume) {
    boot(7, 29, 50);
    svc::audio::setVolume(0);
    addAlarm(7, 30);
    run(11000);
    CHECK(alarms::ringing().active);
    CHECK_EQ(host::volume(), 40);
    svc::audio::setVolume(10);  // turned down while it rings: still the floor
    CHECK_EQ(host::volume(), 40);
    svc::audio::setVolume(0);
    alarms::stopRinging();
    CHECK_EQ(host::volume(), 0);
    CHECK_EQ(svc::audio::volume(), 0);
}

TEST(alarms_repeating_alarm_never_fires_twice_in_a_minute) {
    boot(7, 29, 50);
    addAlarm(7, 30, kEveryDay);
    run(11000);
    CHECK(alarms::ringing().active);
    alarms::stopRinging();
    run(40000);
    CHECK(!alarms::ringing().active);  // still 07:30
    // The clock is corrected backwards and passes 07:30 again.
    setLocal(2026, 12, 8, 7, 29, 30);
    run(90000);
    CHECK(!alarms::ringing().active);
    CHECK(alarms::snapshot().alarms[0].enabled);
    // Next day it rings as usual (a clock change is noticed within 30 s).
    setLocal(2026, 12, 9, 7, 29, 50);
    run(41000);
    CHECK(alarms::ringing().active);
}

TEST(alarms_set_for_the_current_minute_waits_for_tomorrow) {
    boot(7, 30, 20);
    addAlarm(7, 30);
    run(60000);
    CHECK(!alarms::ringing().active);
    CHECK_EQ(alarms::nextFire(alarms::snapshot().alarms[0], svc::clock::local()).day, 9);  // tomorrow
    run(24 * 3600 * 1000 - 60000);
    CHECK(alarms::ringing().active);
}

TEST(alarms_clock_jumps) {
    // Missed by less than a minute (the device was busy, or the clock was set): rings.
    boot(7, 0, 0);
    addAlarm(7, 30, kEveryDay);
    setLocal(2026, 12, 8, 7, 30, 20);
    run(30000);
    CHECK(alarms::ringing().active);

    // Jumped far past it: skipped, and still set for tomorrow.
    boot(7, 0, 0);
    addAlarm(7, 30);
    setLocal(2026, 12, 8, 7, 40, 0);
    run(60000);
    CHECK(!alarms::ringing().active);
    CHECK(alarms::snapshot().alarms[0].enabled);
    CHECK_EQ(alarms::nextFire(alarms::snapshot().alarms[0], svc::clock::local()).day, 9);  // tomorrow

    // Jumped backwards: the timer armed for the old time must not ring early.
    boot(7, 29, 0);
    addAlarm(7, 30);
    setLocal(2026, 12, 8, 6, 29, 0);
    run(120000);
    CHECK(!alarms::ringing().active);
    run(3600 * 1000);
    CHECK(alarms::ringing().active);

    // Powered on just after the alarm's time.
    host::reset();
    setLocal(2026, 12, 8, 6, 0, 0);
    begin();
    addAlarm(7, 30, kEveryDay);
    setLocal(2026, 12, 8, 7, 30, 45);
    begin();
    CHECK(alarms::ringing().active);
}

TEST(alarms_follow_a_time_zone_change) {
    // 22:00 UTC is 07:00 in Tokyo and 06:00 in Shanghai.
    host::reset();
    host::setWallClock(core::fromCivil({2026, 12, 8, 22, 0, 0, 0}));
    svc::settings::begin();
    svc::settings::setString(key::kTimeZone, "Asia/Tokyo");
    begin();
    CHECK_EQ(svc::clock::local().hour, 7);
    addAlarm(7, 30, kEveryDay);
    svc::settings::setString(key::kTimeZone, "Asia/Shanghai");
    CHECK_EQ(svc::clock::local().hour, 6);
    run(31 * 60 * 1000);  // 07:31 in Tokyo: the alarm now belongs to Shanghai's morning
    CHECK(!alarms::ringing().active);
    run(58 * 60 * 1000);
    CHECK(!alarms::ringing().active);
    run(2 * 60 * 1000);
    CHECK(alarms::ringing().active);
    CHECK_EQ(alarms::ringing().time, std::string("07:30"));

    // Moving east past the alarm's time skips it for the day.
    alarms::stopRinging();
    addAlarm(9, 0, kEveryDay);
    svc::settings::setString(key::kTimeZone, "Asia/Tokyo");  // 08:31 there
    run(20 * 60 * 1000);
    CHECK(!alarms::ringing().active);
    run(10 * 60 * 1000);
    CHECK(alarms::ringing().active);
}

TEST(alarms_snooze_rings_again_after_nine_minutes) {
    boot(7, 29, 59);
    addAlarm(7, 30, kEveryDay, true, "Up");
    run(2000);
    CHECK(alarms::ringing().active);
    alarms::snooze();
    CHECK(!alarms::ringing().active);
    CHECK_EQ(host::activePcmVoices(), 0);
    run(alarms::kSnoozeMs - 1000);
    CHECK(!alarms::ringing().active);
    // Snoozing counts on the monotonic clock: setting the time does not shorten it.
    setLocal(2026, 12, 8, 12, 0, 0);
    run(2000);
    CHECK(alarms::ringing().active);
    CHECK_EQ(alarms::ringing().label, std::string("Up"));
    CHECK_EQ(host::activePcmVoices(), 1);
}

TEST(alarms_snooze_ends_with_the_alarm) {
    // Deleted, switched off or edited while snoozed: it does not come back.
    for (int how = 0; how < 3; ++how) {
        boot(7, 29, 59);
        const int id = addAlarm(7, 30, kEveryDay);
        const int other = addAlarm(12, 0, kEveryDay);
        run(2000);
        alarms::snooze();
        Alarm edit = alarms::snapshot().alarms[0];
        CHECK_EQ(edit.id, id);
        edit.label = "Later";
        if (how == 0) CHECK(alarms::remove(id));
        if (how == 1) CHECK(alarms::setEnabled(id, false));
        if (how == 2) CHECK(alarms::update(edit));
        run(alarms::kSnoozeMs + 60 * 1000);
        CHECK(!alarms::ringing().active);
        CHECK_EQ(host::activePcmVoices(), 0);
        CHECK(other != id);
    }
    // Changing another alarm leaves the snooze alone.
    boot(7, 29, 59);
    addAlarm(7, 30, kEveryDay);
    const int other = addAlarm(12, 0, kEveryDay);
    run(2000);
    alarms::snooze();
    CHECK(alarms::remove(other));
    run(alarms::kSnoozeMs + 1000);
    CHECK(alarms::ringing().active);
    // Deleted while it rings (by voice): it can no longer be snoozed, only stopped.
    boot(7, 29, 59);
    const int ringing = addAlarm(7, 30, kEveryDay);
    run(2000);
    CHECK(alarms::ringing().active);
    CHECK(alarms::remove(ringing));
    alarms::snooze();
    CHECK(alarms::ringing().active);
    alarms::stopRinging();
    run(alarms::kSnoozeMs + 60 * 1000);
    CHECK(!alarms::ringing().active);
}

TEST(alarms_every_snoozed_alarm_comes_back) {
    // Two alarms snoozed in turn: snoozing the second does not lose the first.
    boot(7, 29, 59);
    int first = addAlarm(7, 30, kEveryDay);
    const int second = addAlarm(7, 33, kEveryDay);
    run(2000);  // 07:30:01
    CHECK_EQ(alarms::ringing().alarmId, first);
    alarms::snooze();  // back at 07:39:01
    run(3 * 60 * 1000);
    CHECK_EQ(alarms::ringing().alarmId, second);
    alarms::snooze();  // back at 07:42:01
    run(6 * 60 * 1000 - 2000);
    CHECK(!alarms::ringing().active);
    run(3000);
    CHECK_EQ(alarms::ringing().alarmId, first);
    alarms::stopRinging();
    run(3 * 60 * 1000);
    CHECK_EQ(alarms::ringing().alarmId, second);
    alarms::stopRinging();
    run(alarms::kSnoozeMs + 60 * 1000);
    CHECK(!alarms::ringing().active);

    // One that comes back while another rings waits for it to end, then rings.
    boot(7, 29, 59);
    first = addAlarm(7, 30, kEveryDay);
    const int third = addAlarm(7, 39, kEveryDay);
    run(2000);
    alarms::snooze();  // back at 07:39:01, while the 07:39 alarm rings
    run(alarms::kSnoozeMs + 5000);
    CHECK_EQ(alarms::ringing().alarmId, third);
    CHECK_EQ(stopAndNext().alarmId, first);
    CHECK(alarms::ringing().canSnooze);
}

TEST(alarms_one_that_goes_off_while_another_rings_waits_its_turn) {
    // An alarm due while another rings: it rings once that one is stopped.
    boot(7, 29, 59);
    const int first = addAlarm(7, 30, kEveryDay);
    const int second = addAlarm(7, 31, kEveryDay, false);
    run(2000);
    CHECK_EQ(alarms::ringing().alarmId, first);
    run(60 * 1000);  // 07:31:01
    CHECK_EQ(alarms::ringing().alarmId, first);
    CHECK(alarms::ringing().canSnooze);
    CHECK_EQ(stopAndNext().alarmId, second);
    CHECK_EQ(alarms::ringing().time, std::string("07:31"));
    CHECK(!alarms::ringing().canSnooze);
    alarms::stopRinging();
    run(alarms::kAutoSilenceMs + 60 * 1000);
    CHECK(!alarms::ringing().active);

    // ... or snoozed, or silences itself.
    for (int how = 0; how < 2; ++how) {
        boot(7, 29, 59);
        addAlarm(7, 30, kEveryDay);
        const int waiting = addAlarm(7, 31, kEveryDay);
        if (how == 0) {
            run(62 * 1000);
            alarms::snooze();
            run(100);
        } else {
            run(alarms::kAutoSilenceMs + 1000);
        }
        CHECK_EQ(alarms::ringing().alarmId, waiting);
    }

    // A snoozed alarm that has come back is not lost to the next one either.
    boot(7, 29, 59);
    const int early = addAlarm(7, 30, kEveryDay);
    const int late = addAlarm(7, 40, kEveryDay);
    run(2000);
    alarms::snooze();  // back at 07:39:01
    run(alarms::kSnoozeMs + 61 * 1000);  // 07:40:02
    CHECK_EQ(alarms::ringing().alarmId, early);
    CHECK_EQ(stopAndNext().alarmId, late);

    // The timer and an alarm, each way round.
    boot(7, 29, 59);
    const int alarm = addAlarm(7, 30, kEveryDay);
    alarms::timer::start(30);
    run(2000);
    CHECK_EQ(alarms::ringing().alarmId, alarm);
    run(30 * 1000);
    CHECK_EQ(alarms::ringing().alarmId, alarm);
    CHECK(alarms::snapshot().timer.state == TimerState::Done);
    CHECK(stopAndNext().kind == alarms::RingKind::Timer);
    CHECK(!stopAndNext().active);
    CHECK(alarms::snapshot().timer.state == TimerState::Idle);
    boot(7, 29, 0);
    const int after = addAlarm(7, 30, kEveryDay);
    alarms::timer::start(30);
    run(31 * 1000);
    CHECK(alarms::ringing().kind == alarms::RingKind::Timer);
    run(31 * 1000);
    CHECK(alarms::ringing().kind == alarms::RingKind::Timer);
    CHECK_EQ(stopAndNext().alarmId, after);
}

TEST(alarms_a_waiting_ring_ends_with_its_alarm_or_timer) {
    // Deleted, switched off or edited while it waits: it does not ring.
    for (int how = 0; how < 3; ++how) {
        boot(7, 29, 59);
        addAlarm(7, 30, kEveryDay);
        const int waiting = addAlarm(7, 31, kEveryDay);
        run(62 * 1000);
        Alarm edit = alarms::snapshot().alarms[1];
        CHECK_EQ(edit.id, waiting);
        edit.label = "Later";
        if (how == 0) CHECK(alarms::remove(waiting));
        if (how == 1) CHECK(alarms::setEnabled(waiting, false));
        if (how == 2) CHECK(alarms::update(edit));
        CHECK(!stopAndNext().active);
    }
    // The timer cancelled or started again while its ring waits.
    for (int how = 0; how < 2; ++how) {
        boot(7, 29, 59);
        addAlarm(7, 30, kEveryDay);
        alarms::timer::start(10);
        run(12 * 1000);
        CHECK(alarms::ringing().kind == alarms::RingKind::Alarm);
        if (how == 0) alarms::timer::cancel();
        if (how == 1) alarms::timer::start(600);
        CHECK(!stopAndNext().active);
        CHECK(alarms::snapshot().timer.state == (how == 0 ? TimerState::Idle : TimerState::Running));
    }
}

TEST(alarms_in_the_hour_daylight_time_skips_ring_after_it) {
    boot(12, 0, 0);
    svc::settings::setString(key::kTimeZone, "America/New_York");
    // 2026-03-08: 01:59:50 EST; ten seconds later it is 03:00 EDT.
    host::setWallClock(core::fromCivil({2026, 3, 8, 6, 59, 50, 0}));
    run(0);
    const int once = addAlarm(2, 30);
    run(9000);
    CHECK(!alarms::ringing().active);
    // The skipped times have no instant of their own to wake up for: the half-minute check finds them.
    run(31000);
    CHECK_EQ(core::isoDateTime(svc::clock::local()).substr(0, 16), std::string("2026-03-08T03:00"));
    CHECK(alarms::ringing().active);
    CHECK_EQ(alarms::ringing().time, std::string("02:30"));
    CHECK_EQ(alarms::snapshot().alarms[0].id, once);
    CHECK(!alarms::snapshot().alarms[0].enabled);
    // It rings once, and an alarm set in that first minute for the skipped hour waits a day.
    alarms::stopRinging();
    const int late = addAlarm(2, 45);
    run(10 * 60 * 1000);
    CHECK(!alarms::ringing().active);
    CHECK_EQ(alarms::snapshot().alarms.back().id, late);
    CHECK(alarms::snapshot().alarms.back().enabled);
    run(24 * 3600 * 1000 - 20 * 60 * 1000);  // 02:50 the next day
    CHECK(alarms::ringing().active);
}

TEST(alarms_labels_are_cut_to_fit) {
    boot(12, 0, 0);
    // The assistant may send any length; the store holds the whole list in 4000 bytes.
    std::string longLabel;
    for (int i = 0; i < 200; ++i) longLabel += "闹";
    for (size_t i = 0; i < alarms::kMaxAlarms; ++i) CHECK(addAlarm(8, static_cast<int>(i), 0, true, longLabel.c_str()) > 0);
    Alarm edit = alarms::snapshot().alarms[0];
    CHECK_EQ(edit.label, longLabel.substr(0, alarms::kMaxLabelLength * 3));
    edit.label = std::string(500, '\x01');  // the longest when written out
    CHECK(alarms::update(edit));
    CHECK_EQ(alarms::snapshot().alarms[0].label.size(), alarms::kMaxLabelLength);
    std::string stored;
    CHECK(hal::kv::getString("alarms", "list", stored));
    CHECK(stored.size() < 4000);

    alarms::begin();  // as after a restart: nothing was lost
    CHECK_EQ(alarms::snapshot().alarms.size(), alarms::kMaxAlarms);
    CHECK_EQ(alarms::snapshot().alarms[1].label, longLabel.substr(0, alarms::kMaxLabelLength * 3));
}

TEST(alarms_import_the_older_firmwares_alarm_once) {
    host::reset();
    setLocal(2026, 12, 8, 12, 0, 0);
    hal::kv::setInt("alarm_v1", "enabled", 1);
    hal::kv::setInt("alarm_v1", "hour", 6);
    hal::kv::setInt("alarm_v1", "minute", 45);
    begin();
    std::vector<Alarm> list = alarms::snapshot().alarms;
    CHECK_EQ(list.size(), size_t{1});
    CHECK_EQ(list[0].hour, 6);
    CHECK_EQ(list[0].minute, 45);
    CHECK_EQ(list[0].repeat, 0);
    CHECK(list[0].enabled);
    CHECK(list[0].id > 0);
    int64_t value = 0;
    CHECK(!hal::kv::getInt("alarm_v1", "hour", value));

    // Old keys that appear later are nobody's; and what was imported is kept.
    hal::kv::setInt("alarm_v1", "enabled", 1);
    hal::kv::setInt("alarm_v1", "hour", 9);
    hal::kv::setInt("alarm_v1", "minute", 0);
    alarms::begin();
    CHECK_EQ(alarms::snapshot().alarms.size(), size_t{1});
    CHECK_EQ(alarms::snapshot().alarms[0].hour, 6);

    // Switched off, incomplete or out of range.
    host::reset();
    hal::kv::setInt("alarm_v1", "enabled", 0);
    hal::kv::setInt("alarm_v1", "hour", 23);
    hal::kv::setInt("alarm_v1", "minute", 59);
    begin();
    list = alarms::snapshot().alarms;
    CHECK_EQ(list.size(), size_t{1});
    CHECK(!list[0].enabled);

    host::reset();
    hal::kv::setInt("alarm_v1", "enabled", 1);
    hal::kv::setInt("alarm_v1", "hour", 7);
    begin();
    CHECK(alarms::snapshot().alarms.empty());

    host::reset();
    hal::kv::setInt("alarm_v1", "enabled", 1);
    hal::kv::setInt("alarm_v1", "hour", 24);
    hal::kv::setInt("alarm_v1", "minute", 0);
    begin();
    CHECK(alarms::snapshot().alarms.empty());
    CHECK(alarms::add({}) > 0);
}

TEST(alarms_snooze_only_when_allowed) {
    boot(7, 29, 59);
    addAlarm(7, 30, 0, false);
    run(2000);
    CHECK(alarms::ringing().active);
    CHECK(!alarms::ringing().canSnooze);
    alarms::snooze();
    CHECK(alarms::ringing().active);
}

TEST(alarms_ringing_silences_itself_after_ten_minutes) {
    boot(7, 29, 59);
    addAlarm(7, 30);
    run(2000);
    run(alarms::kAutoSilenceMs - 3000);
    CHECK(alarms::ringing().active);
    run(4000);
    CHECK(!alarms::ringing().active);
    CHECK_EQ(host::activePcmVoices(), 0);
}

TEST(alarms_list_is_sorted_limited_and_persistent) {
    boot(12, 0, 0);
    const int late = addAlarm(22, 15, kWeekdays, false, "夜");
    const int early = addAlarm(6, 5);
    CHECK(late != early);
    CHECK_EQ(alarms::add({0, 24, 0, 0, "", true, true}), 0);
    CHECK_EQ(alarms::add({0, 7, 60, 0, "", true, true}), 0);
    for (size_t i = 2; i < alarms::kMaxAlarms; ++i) CHECK(addAlarm(8, static_cast<int>(i)) > 0);
    CHECK_EQ(addAlarm(9, 0), 0);
    CHECK(alarms::remove(early));
    CHECK(!alarms::remove(early));
    CHECK(alarms::setEnabled(late, false));
    Alarm edit = alarms::snapshot().alarms.back();
    CHECK_EQ(edit.id, late);
    edit.hour = 5;
    CHECK(alarms::update(edit));
    edit.id = 999;
    CHECK(!alarms::update(edit));

    alarms::begin();  // as after a restart
    const std::vector<Alarm> list = alarms::snapshot().alarms;
    CHECK_EQ(list.size(), alarms::kMaxAlarms - 1);
    CHECK_EQ(list[0].id, late);
    CHECK_EQ(list[0].hour, 5);
    CHECK_EQ(list[0].minute, 15);
    CHECK_EQ(list[0].repeat, kWeekdays);
    CHECK_EQ(list[0].label, std::string("夜"));
    CHECK(!list[0].enabled);
    CHECK(!list[0].snooze);
    CHECK_EQ(list[1].hour, 8);
    CHECK_EQ(addAlarm(9, 0), late + static_cast<int>(alarms::kMaxAlarms));  // ids are not reused while in the list
}

TEST(alarms_timer_counts_down_pauses_and_ignores_the_wall_clock) {
    boot(10, 0, 0);
    alarms::timer::start(60);
    run(30000);
    alarms::Timer t = alarms::snapshot().timer;
    CHECK(t.state == TimerState::Running);
    CHECK_EQ(t.durationSeconds, 60u);
    CHECK_EQ(t.remainingMs, 30000u);
    std::string text;
    CHECK(hasTimerActivity(&text));
    CHECK_EQ(text, std::string("0:30"));

    alarms::timer::pause();
    run(100000);
    setLocal(2027, 1, 1, 0, 0, 0);
    t = alarms::snapshot().timer;
    CHECK(t.state == TimerState::Paused);
    CHECK_EQ(t.remainingMs, 30000u);
    CHECK(hasTimerActivity(&text));
    CHECK_EQ(text, std::string("0:30"));

    alarms::timer::resume();
    setLocal(2020, 1, 1, 0, 0, 0);  // not even a valid time
    run(29000);
    CHECK(alarms::snapshot().timer.state == TimerState::Running);
    CHECK_EQ(alarms::snapshot().timer.remainingMs, 1000u);
    CHECK(!alarms::ringing().active);
    run(1000);
    CHECK(alarms::snapshot().timer.state == TimerState::Done);
    CHECK_EQ(alarms::snapshot().timer.remainingMs, 0u);
    const alarms::Ringing ring = alarms::ringing();
    CHECK(ring.active);
    CHECK(ring.kind == alarms::RingKind::Timer);
    CHECK_EQ(ring.time, std::string("1:00"));
    CHECK(!ring.canSnooze);
    CHECK(!hasTimerActivity());
    CHECK_EQ(host::activePcmVoices(), 1);
    alarms::snooze();
    CHECK(alarms::ringing().active);  // timers do not snooze
    alarms::stopRinging();
    CHECK(alarms::snapshot().timer.state == TimerState::Idle);
    CHECK_EQ(host::activePcmVoices(), 0);
}

TEST(alarms_timer_cancel_and_presets) {
    boot(10, 0, 0);
    for (uint32_t seconds : {60u, 120u, 300u, 600u, 120u}) alarms::timer::start(seconds);
    const std::vector<uint32_t> expected = {120, 600, 300};
    CHECK(alarms::snapshot().timer.presets == expected);
    CHECK_EQ(alarms::snapshot().timer.durationSeconds, 120u);
    alarms::timer::cancel();
    CHECK(alarms::snapshot().timer.state == TimerState::Idle);
    CHECK(!hasTimerActivity());
    run(200000);
    CHECK(!alarms::ringing().active);

    // Cancelling a finished timer also stops its ringing.
    alarms::timer::start(1);
    run(1000);
    CHECK(alarms::ringing().active);
    alarms::timer::cancel();
    CHECK(!alarms::ringing().active);

    alarms::begin();
    const std::vector<uint32_t> kept = {1, 120, 600};
    CHECK(alarms::snapshot().timer.presets == kept);
}

TEST(alarms_stopwatch_laps) {
    boot(10, 0, 0);
    alarms::stopwatch::lap();  // not running: ignored
    alarms::stopwatch::start();
    run(1234);
    alarms::stopwatch::lap();
    run(1000);
    alarms::stopwatch::lap();
    alarms::stopwatch::stop();
    run(5000);
    setLocal(2030, 1, 1, 0, 0, 0);
    alarms::Stopwatch w = alarms::snapshot().stopwatch;
    CHECK(!w.running);
    CHECK_EQ(w.elapsedMs, 2234u);
    const std::vector<uint32_t> laps = {1234, 2234};
    CHECK(w.laps == laps);
    alarms::stopwatch::start();
    run(100);
    w = alarms::snapshot().stopwatch;
    CHECK(w.running);
    CHECK_EQ(w.elapsedMs, 2334u);
    for (int i = 0; i < 200; ++i) {
        run(7);
        alarms::stopwatch::lap();
    }
    CHECK_EQ(alarms::snapshot().stopwatch.laps.size(), alarms::kMaxLaps);
    alarms::stopwatch::reset();
    w = alarms::snapshot().stopwatch;
    CHECK(!w.running);
    CHECK_EQ(w.elapsedMs, 0u);
    CHECK(w.laps.empty());
}

TEST(alarms_hourly_chime) {
    boot(8, 59, 50);
    svc::settings::setBool(key::kHourlyChime, true);
    alarms::begin();
    run(9000);
    CHECK_EQ(host::activePcmVoices(), 0);
    run(1500);
    CHECK_EQ(host::activePcmVoices(), 1);  // 09:00
    run(2000);
    CHECK_EQ(host::activePcmVoices(), 0);
    run(50000);
    CHECK_EQ(host::activePcmVoices(), 0);  // once per hour
    run(3600 * 1000 - 54000);  // 09:59:58.5
    CHECK_EQ(host::activePcmVoices(), 0);
    CHECK(soundWithin(2500));  // 10:00
    run(2000);

    // Not at night: 23:00 passes in silence, 07:00 is the first of the day.
    setLocal(2026, 12, 8, 22, 59, 20);
    CHECK(!soundWithin(90000));
    setLocal(2026, 12, 9, 6, 59, 20);
    CHECK(!soundWithin(38000));
    CHECK(soundWithin(4000));
    run(2000);
    // Not during Do Not Disturb.
    svc::settings::setBool(key::kDoNotDisturb, true);
    run(3600 * 1000);
    CHECK_EQ(host::activePcmVoices(), 0);
}

TEST(alarms_ringing_pauses_music_and_gives_it_back) {
    boot(7, 29, 59);
    svc::audio::playStation(3);
    run(300);
    CHECK(svc::audio::snapshot().state == svc::audio::PlayState::Playing);
    addAlarm(7, 30);
    run(2000);
    CHECK(alarms::ringing().active);
    CHECK_EQ(host::mediaSource(), std::string(""));
    alarms::stopRinging();
    run(300);
    CHECK_EQ(host::mediaSource(), std::string("http://ngcdn001.cnr.cn/live/wyzs/index.m3u8"));
    CHECK(svc::audio::snapshot().state == svc::audio::PlayState::Playing);
}

TEST(alarms_one_ring_hands_over_to_the_next_without_the_music) {
    boot(7, 29, 59);
    svc::audio::playStation(3);
    run(300);
    const int first = addAlarm(7, 30, kEveryDay);
    const int second = addAlarm(7, 31, kEveryDay);
    run(62 * 1000);  // 07:31:01: the second waits
    CHECK_EQ(alarms::ringing().alarmId, first);
    // At once, not at the next check, and the radio does not come back in between.
    alarms::stopRinging();
    CHECK_EQ(alarms::ringing().alarmId, second);
    CHECK_EQ(host::mediaSource(), std::string(""));
    run(300);
    CHECK_EQ(host::mediaSource(), std::string(""));
    CHECK(!stopAndNext().active);
    run(300);
    CHECK_EQ(host::mediaSource(), std::string("http://ngcdn001.cnr.cn/live/wyzs/index.m3u8"));

    // The same when the first is snoozed or silences itself.
    for (int how = 0; how < 2; ++how) {
        boot(7, 29, 59);
        svc::audio::playStation(3);
        run(300);
        addAlarm(7, 30, kEveryDay);
        const int waiting = addAlarm(7, 31, kEveryDay);
        run(62 * 1000);
        const size_t plays = host::mediaPlays();
        if (how == 0) {
            alarms::snooze();
            CHECK_EQ(alarms::ringing().alarmId, waiting);
        } else {
            run(alarms::kAutoSilenceMs);
            CHECK_EQ(alarms::ringing().alarmId, waiting);
        }
        CHECK_EQ(host::mediaSource(), std::string(""));
        run(300);
        CHECK_EQ(host::mediaSource(), std::string(""));
        CHECK_EQ(host::mediaPlays(), plays);  // not even for a moment
        CHECK(!stopAndNext().active);
        run(300);
        CHECK_EQ(host::mediaSource(), std::string("http://ngcdn001.cnr.cn/live/wyzs/index.m3u8"));
    }

    // And when the timer is what waits.
    boot(7, 29, 59);
    svc::audio::playStation(3);
    run(300);
    addAlarm(7, 30, kEveryDay);
    alarms::timer::start(30);
    run(32 * 1000);
    CHECK(alarms::snapshot().timer.state == TimerState::Done);
    const size_t plays = host::mediaPlays();
    alarms::stopRinging();
    CHECK(alarms::ringing().kind == alarms::RingKind::Timer);
    run(300);
    CHECK_EQ(host::mediaSource(), std::string(""));
    CHECK_EQ(host::mediaPlays(), plays);
    CHECK(!stopAndNext().active);
    run(300);
    CHECK_EQ(host::mediaSource(), std::string("http://ngcdn001.cnr.cn/live/wyzs/index.m3u8"));
}

TEST(alarms_hourly_chime_gives_way_to_an_alarm_for_that_hour) {
    boot(8, 59, 50);
    svc::settings::setBool(key::kHourlyChime, true);
    alarms::begin();
    addAlarm(9, 0, kEveryDay);
    run(10500);  // 09:00:00.5
    CHECK(alarms::ringing().active);
    CHECK_EQ(host::activePcmVoices(), 1);  // the alarm alone
    // Stopped within the minute, it does not chime late: the alarm stood in for it.
    run(5000);
    alarms::stopRinging();
    CHECK(!soundWithin(60 * 1000));
    // The next hour chimes as usual.
    run(3600 * 1000 - 68000);  // 09:59:57.5
    CHECK(soundWithin(4000));  // the chime comes at 10:00:00.5, on the checks' phase
}
