#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <vector>

#include "platform/host/host.h"
#include "sim_run.h"
#include "svc/battery.h"
#include "svc/notify.h"
#include "svc/settings.h"
#include "test.h"

namespace battery = svc::battery;
namespace settings = svc::settings;

// A check whose failure says where in a trace it happened.
#define CHECK_MSG(cond, ...)                                       \
    do {                                                           \
        if (!(cond)) {                                             \
            char what[200];                                        \
            std::snprintf(what, sizeof what, __VA_ARGS__);         \
            test::fail(__FILE__, __LINE__, what);                  \
        }                                                          \
    } while (0)

namespace {

void boot(int millivolts, bool usbHost = false) {
    host::reset();
    settings::begin();
    svc::notify::begin();
    host::setUsbHost(usbHost);
    host::setBatteryMillivolts(millivolts);
    battery::begin();
}

// One reading of `millivolts`, 10 s on.
void read(int millivolts) {
    host::setBatteryMillivolts(millivolts);
    runFor(10000);
}

// `count` readings of `millivolts`, wandering by +-3 mV as the board's do on the cable.
void hold(int millivolts, int count) {
    for (int i = 0; i < count; ++i) read(millivolts + (i % 3 - 1) * 3);
}

// What a check about the cable reads: "C" charging, "E" external, then the level.
std::string shown() {
    const battery::Snapshot state = battery::snapshot();
    return std::string(state.charging ? "C" : "-") + (state.external ? "E" : "-") + " " + std::to_string(state.percent);
}

std::string expect(const char* flags, int millivolts) {
    return std::string(flags) + " " + std::to_string(battery::percentFromMillivolts(millivolts));
}

}  // namespace

TEST(battery_percent_follows_the_curve) {
    CHECK_EQ(battery::percentFromMillivolts(4200), 100);
    // A full cell read 4095..4125 mV for the first 8 minutes off the cable.
    CHECK_EQ(battery::percentFromMillivolts(4100), 100);
    CHECK_EQ(battery::percentFromMillivolts(4095), 99);
    CHECK_EQ(battery::percentFromMillivolts(4070), 95);
    CHECK_EQ(battery::percentFromMillivolts(3970), 80);
    CHECK_EQ(battery::percentFromMillivolts(3790), 50);
    CHECK_EQ(battery::percentFromMillivolts(3780), 48);
    CHECK_EQ(battery::percentFromMillivolts(3600), 10);
    CHECK_EQ(battery::percentFromMillivolts(3400), 3);
    CHECK_EQ(battery::percentFromMillivolts(3300), 0);
    CHECK_EQ(battery::percentFromMillivolts(2500), 0);
    // Not a straight line: the middle of the voltage range is well below half charge.
    CHECK(battery::percentFromMillivolts(3710) < 35);
    int previous = 0;
    for (int mv = 3000; mv <= 4300; ++mv) {
        const int percent = battery::percentFromMillivolts(mv);
        CHECK(percent >= previous && percent <= 100);
        previous = percent;
    }
}

TEST(battery_reads_at_boot_and_every_10_seconds) {
    boot(3790);
    battery::Snapshot state = battery::snapshot();
    CHECK(state.valid);
    CHECK_EQ(state.millivolts, 3790);
    CHECK_EQ(state.percent, 50);
    CHECK(!state.charging && !state.external && !state.low && !state.lowPowerMode);

    const uint32_t before = battery::version();
    host::setBatteryMillivolts(3770);
    runFor(9000);
    CHECK_EQ(battery::version(), before);
    runFor(1000);  // one reading of 3770 is outvoted by the two before it
    CHECK_EQ(battery::snapshot().millivolts, 3790);
    runFor(10000);
    CHECK_EQ(battery::snapshot().millivolts, 3770);
    CHECK_EQ(battery::snapshot().percent, 49);  // the level follows an average
    CHECK(battery::version() != before);
    runFor(110000);
    CHECK_EQ(battery::snapshot().percent, 45);
}

// Off the cable the readings wander by +-9 mV (the board trace); the level
// steps down at most once on them, and never up.
TEST(battery_noise_does_not_flicker) {
    boot(3790);  // 50 %, a point every 4 mV here
    int changes = 0;
    int level = battery::snapshot().percent;
    const uint32_t before = battery::version();
    for (int round = 0; round < 5; ++round) {
        for (int mv : {3799, 3781, 3793, 3787, 3796, 3784}) {
            read(mv);
            if (battery::snapshot().percent != level) {
                level = battery::snapshot().percent;
                ++changes;
            }
        }
    }
    CHECK_MSG(changes <= 1, "the level changed %d times", changes);
    CHECK(level == 49 || level == 50);
    CHECK_MSG(battery::version() - before <= 2, "%u redraws for noise", unsigned(battery::version() - before));
    // A heavy load let go raises the reading, not the level.
    host::setBatteryMillivolts(3810);
    runFor(60000);
    CHECK_EQ(battery::snapshot().percent, level);
}

// Off the cable the cell only discharges: readings that wander around a falling
// voltage never raise the level.
TEST(battery_level_only_falls_off_the_cable) {
    boot(3900);
    int last = battery::snapshot().percent;
    int step = 0;
    for (int mv = 3900; mv >= 3500; mv -= 2) {
        read(mv + (step++ % 5 - 2) * 4);  // -8..+8 mV
        CHECK_MSG(battery::snapshot().percent <= last, "%d %% after %d %% at %d mV", battery::snapshot().percent, last,
                  mv);
        last = battery::snapshot().percent;
        CHECK(!battery::snapshot().charging && !battery::snapshot().external);
    }
    CHECK(last <= 6);
}

TEST(battery_keeps_the_last_reading_when_the_adc_fails) {
    host::reset();
    settings::begin();
    host::setBatteryMillivolts(0);  // the fake fails
    battery::begin();
    CHECK(!battery::snapshot().valid);
    const uint32_t before = battery::version();
    runFor(30000);
    CHECK(!battery::snapshot().valid);
    CHECK_EQ(battery::version(), before);
    read(3900);
    CHECK(battery::snapshot().valid);
    CHECK_EQ(battery::snapshot().percent, 70);
    read(0);
    read(0);
    CHECK(battery::snapshot().valid);
    CHECK_EQ(battery::snapshot().millivolts, 3900);
    CHECK_EQ(shown(), std::string("-- 70"));
    // A failure between the plug and the readings that show it.
    host::setUsbHost(true);
    read(3966);
    read(0);
    read(3966);
    CHECK_EQ(shown(), std::string("CE 70"));
}

// A divider or ADC that fails reads what no cell gives. Taken as a level, a reading
// near 0 mV would raise the low-battery banner and force low power mode.
TEST(battery_ignores_a_reading_no_cell_gives) {
    boot(3900);
    for (int mv : {300, 2400, 4600}) {
        hold(mv, 3);
        CHECK_MSG(shown() == "-- 70" && !battery::snapshot().low, "%s after %d mV", shown().c_str(), mv);
        CHECK_EQ(battery::snapshot().millivolts, 3900);
    }
    boot(1000);
    CHECK(!battery::snapshot().valid);
}

// --- Board traces ------------------------------------------------------------------

namespace {

struct TracePoint {
    uint32_t ms;
    int millivolts;
    bool usb;
};

// tests/fixtures/battery: traces a diagnostic build recorded on the board, every
// 2 s the median, lowest and highest of 16 readMillivolts calls (in mV at the cell)
// and whether a USB host was attached; loads_and_charge.csv also has the load the
// build ran (0 none, 1 the radio, 2 a 440 Hz tone).
std::vector<TracePoint> loadTrace(const char* name) {
    const std::string here = __FILE__;
    std::ifstream file(here.substr(0, here.rfind('/')) + "/../fixtures/battery/" + name);
    std::vector<TracePoint> points;
    std::string line;
    std::getline(file, line);  // header
    while (std::getline(file, line)) {
        unsigned long ms = 0;
        int median = 0, low = 0, high = 0, usb = 0;
        if (std::sscanf(line.c_str(), "%lu,%d,%d,%d,%d", &ms, &median, &low, &high, &usb) == 5) {
            points.push_back({static_cast<uint32_t>(ms), median, usb != 0});
        }
    }
    return points;
}

// Times in a trace, [from, to).
struct Span {
    uint32_t from;
    uint32_t to;
};
constexpr uint32_t kEnd = UINT32_MAX;

// Whether all of [at - latency, at] lies in one of `spans` (1), none of it does (0),
// or it straddles an edge (-1, not checked).
int settled(const std::vector<Span>& spans, uint32_t at, uint32_t latency) {
    const uint32_t from = at > latency ? at - latency : 0;
    for (const Span& s : spans) {
        if (from >= s.from && at < s.to) return 1;
        if (at >= s.from && from < s.to) return -1;
    }
    return 0;
}

void replayFrom(const std::vector<TracePoint>& trace, const char* name, const std::vector<Span>& cable,
                const std::vector<Span>& charging, bool host, uint32_t externalMs, uint32_t chargingMs) {
    constexpr uint32_t kLatencyMs = 30000;
    const char* how = host ? "host" : "no host";
    boot(trace[0].millivolts, host && trace[0].usb);
    int last = battery::snapshot().percent;
    // The first readings are under boot's load (the older traces read 4131 mV,
    // one call 4074): the level is checked from a minute on.
    constexpr uint32_t kBootMs = 60000;
    for (size_t i = 0; i + 1 < trace.size(); ++i) {
        host::setBatteryMillivolts(trace[i].millivolts);
        if (host) host::setUsbHost(trace[i].usb);
        runFor(trace[i + 1].ms - trace[i].ms);
        const uint32_t at = trace[i].ms;
        const battery::Snapshot state = battery::snapshot();
        const int onCable = settled(cable, at, kLatencyMs);
        const int charges = settled(charging, at, kLatencyMs);
        if (const int settledCharging = settled(charging, at, chargingMs); settledCharging >= 0) {
            CHECK_MSG(state.charging == (settledCharging == 1), "%s, %s, from %u ms: charging %d at %u ms", name, how,
                      unsigned(trace[0].ms), state.charging, unsigned(at));
        }
        if (const int settledCable = settled(cable, at, externalMs); settledCable >= 0) {
            CHECK_MSG(state.external == (settledCable == 1), "%s, %s, from %u ms: external %d at %u ms", name, how,
                      unsigned(trace[0].ms), state.external, unsigned(at));
        }
        if (onCable == 1 && charges == 0 && at - trace[0].ms >= kBootMs) {
            CHECK_MSG(state.percent == 100, "%s, %s, from %u ms: %d %% full on the cable at %u ms", name, how,
                      unsigned(trace[0].ms), state.percent, unsigned(at));
        }
        if (onCable == 0) {
            CHECK_MSG(state.percent <= last, "%s, %s, from %u ms: %d %% after %d %% off the cable at %u ms", name,
                      how, unsigned(trace[0].ms), state.percent, last, unsigned(at));
        }
        if (onCable == 1) {
            CHECK_MSG(state.percent >= last, "%s, %s, from %u ms: %d %% after %d %% on the cable at %u ms", name,
                      how, unsigned(trace[0].ms), state.percent, last, unsigned(at));
        }
        last = state.percent;
    }
}

// Replays a board trace and checks what the service shows against when the
// cable was in and when the charger charged. With `host` the service is also told
// what the trace's host column says, as on a computer; without, as on a charger
// with no data. The service reads every 10 s and takes the median of three: a
// change shows within 30 s (`externalMs` for the cable, `chargingMs` for the
// charger). The trace has a row every
// 2 s, so each of the five phases of the service's reading against it is replayed.
void replay(const char* name, const std::vector<Span>& cable, const std::vector<Span>& charging, bool host,
            uint32_t externalMs = 30000, uint32_t chargingMs = 30000) {
    const std::vector<TracePoint> whole = loadTrace(name);
    CHECK(whole.size() > 100);
    for (size_t phase = 0; phase < 5; ++phase) {
        replayFrom({whole.begin() + phase, whole.end()}, name, cable, charging, host, externalMs, chargingMs);
    }
}

}  // namespace

// 2026-12-18, the board idle with its screen on, the user watching the CHG LED:
// full on a USB host; unplugged at 14:25:27 (396.5 s); plugged at 14:35:07
// (976.5 s), the LED on; the LED off at 14:42 (the reading fell 27 mV at 14:42:35,
// 1424.5 s); unplugged at 14:49:27 (1836.5 s); plugged at 14:57:37 (2326.5 s);
// the LED off before 15:08 (the fall at 15:03:07, 2656.5 s).
TEST(battery_follows_a_board_trace_of_two_charges) {
    const std::vector<Span> cable = {{0, 396548}, {976545, 1836548}, {2326547, kEnd}};
    const std::vector<Span> charging = {{976545, 1424545}, {2326547, 2656545}};
    replay("plug_charge_unplug.csv", cable, charging, true);
    replay("plug_charge_unplug.csv", cable, charging, false);
}

// An older trace, the LED not watched: full on a USB host, unplugged at 100.5 s
// (-96 mV under a heavier load), plugged at 507 s (+144 mV) and charging (4161 to
// 4170 mV, the charger's band) until the trace ends.
TEST(battery_follows_a_board_trace_of_unplug_and_replug) {
    const std::vector<Span> cable = {{0, 100507}, {507057, kEnd}};
    const std::vector<Span> charging = {{507057, kEnd}};
    replay("unplug_replug.csv", cable, charging, true);
    replay("unplug_replug.csv", cable, charging, false);
}

// The same with the radio playing on battery from 188.6 s, plugged at 394.8 s and
// charging at 4155..4161 mV until a 12 mV fall at 536.9 s to where a full cell rests
// (4140..4146). The radio playing on USB from 950 s to 1070 s lifts the reading
// 15 mV, into the charger's band, and is not a charge.
TEST(battery_follows_a_board_trace_with_the_radio_playing) {
    const std::vector<Span> cable = {{0, 188579}, {394796, kEnd}};
    const std::vector<Span> charging = {{394796, 536931}};
    replay("unplug_radio_replug.csv", cable, charging, true);
    replay("unplug_radio_replug.csv", cable, charging, false);
}

// 2026-12-18 on today's firmware, the screen on: full on a USB host; unplugged at
// 16:42:59 (108.6 s); on battery the radio from 234 s to 414 s, a 440 Hz tone from
// 594 s to 773 s and the radio again from 954 s to 1134 s, each moving the reading
// 15 mV at most; plugged at 17:05:07 (1436.5 s), the LED on; the LED off at 17:14
// (the reading fell 21 mV at 17:14:02, 1972 s) and the cell resting at 4146..4158
// mV. Off the cable a full cell read 4131 mV now and then until 75 s after the
// unplug, which only a cable gives elsewhere. The end's fall reached 20 mV under
// the charge's highest average at the first reading of 4155 or less, 45 s after
// the LED at one sampling phase.
TEST(battery_follows_a_board_trace_of_loads_and_a_charge) {
    const std::vector<Span> cable = {{0, 108622}, {1436531, kEnd}};
    const std::vector<Span> charging = {{1436531, 1972000}};
    replay("loads_and_charge.csv", cable, charging, true, 80000, 50000);
    replay("loads_and_charge.csv", cable, charging, false, 80000, 50000);
}

// --- The cable goes in and comes out -----------------------------------------------------

// A plug steps the reading by 63 mV or more; it shows at the next reading, with
// the level where it was: the lift is not charge.
TEST(battery_a_plug_shows_charging_at_the_next_reading) {
    boot(4100);
    hold(4100, 6);
    read(4164);
    CHECK_EQ(shown(), std::string("-- 100"));
    read(4164);
    CHECK_EQ(shown(), std::string("CE 100"));
    boot(3800);
    hold(3800, 6);
    host::setUsbHost(true);
    read(3866);
    read(3866);
    CHECK_EQ(shown(), expect("CE", 3800));
    hold(3866, 30);
    CHECK_EQ(shown(), expect("CE", 3800));
}

// On battery a heavy load that stops lifts the reading as much as a plug: the
// radio's unplug fell 66 mV more than an idle one. Without a host, a rise that
// does not reach where only a cable reads is not a plug.
TEST(battery_a_heavy_load_stopping_on_battery_is_not_a_plug) {
    boot(3740);
    hold(3740, 6);
    const int level = battery::snapshot().percent;
    hold(3806, 30);
    CHECK_EQ(shown(), "-- " + std::to_string(level));
    boot(4040);
    hold(4040, 6);
    hold(4106, 30);
    CHECK(!battery::snapshot().charging && !battery::snapshot().external);
}

// On a charger without data: the plug, the end of the charge, the unplug, all
// from the voltage. The level is 100 on the cable once full, and does not move at
// the unplug.
TEST(battery_a_charger_without_data_plug_end_unplug) {
    boot(4100);
    hold(4100, 6);
    read(4164);
    hold(4166, 40);  // the charger tops the cell up
    CHECK_EQ(shown(), std::string("CE 100"));
    read(4142);  // and stops
    read(4142);
    CHECK_EQ(shown(), std::string("-E 100"));
    hold(4142, 360);  // an hour on the cable
    CHECK_EQ(shown(), std::string("-E 100"));
    read(4122);  // the cable comes out: 20 mV under the board's own load
    read(4122);
    CHECK_EQ(shown(), std::string("-- 100"));
    for (int mv = 4120; mv >= 4095; mv -= 1) read(mv);  // the cell relaxes
    hold(4095, 12);
    CHECK_EQ(shown(), std::string("-- 99"));
}

// The charger back a few minutes after an unplug from full: the reading had fallen
// only 18..21 mV and relaxed a little more, and rises into the charger's band.
TEST(battery_a_quick_replug_shows_charging) {
    for (bool usb : {true, false}) {
        boot(4142, usb);
        hold(4142, 12);
        host::setUsbHost(false);
        read(4124);
        read(4124);
        hold(4122, 6);
        CHECK_EQ(shown(), std::string("-- 100"));
        host::setUsbHost(usb);
        read(4157);
        read(4157);
        CHECK_MSG(shown() == "CE 100", "%s, %s", shown().c_str(), usb ? "host" : "no host");
    }
}

TEST(battery_unplug_mid_charge_is_seen_at_the_next_reading) {
    for (bool usb : {false, true}) {
        // Without a host only a plug near full shows, from 4100 mV.
        const int from = usb ? 3800 : 4100;
        boot(from);
        hold(from, 3);
        host::setUsbHost(usb);
        read(from + 130);
        read(from + 130);
        hold(from + 130, 12);
        CHECK_EQ(shown(), expect("CE", from));
        host::setUsbHost(false);
        read(from + 5);
        read(from + 5);
        CHECK_EQ(shown(), expect("--", from));
    }
}

// The cable in and out again between two readings, or a load letting go for one:
// nothing shows, and the reading that stepped does not move the level.
TEST(battery_a_step_gone_at_the_next_reading_changes_nothing) {
    boot(3800);
    read(3900);
    read(3800);
    for (int i = 0; i < 6; ++i) {
        CHECK_EQ(shown(), std::string("-- 53"));
        read(3800);
    }
}

TEST(battery_ignores_a_load_letting_go_and_a_slow_drift) {
    boot(3800);
    host::setBatteryMillivolts(3835);  // a heavy load lets go: under the step
    runFor(30000);
    CHECK(!battery::snapshot().charging && !battery::snapshot().external);
    // A slow drift upwards (warming up) is not a charger either.
    for (int mv = 3840; mv <= 3960; mv += 8) read(mv);
    CHECK(!battery::snapshot().charging && !battery::snapshot().external);
}

// One wild reading while charging, or off the cable, moves nothing: each
// reading is the median of three. The board gave one 21 mV low off the cable.
TEST(battery_an_outlier_changes_nothing) {
    boot(4100);
    read(4164);
    read(4164);
    hold(4166, 6);
    const uint32_t before = battery::version();
    read(4130);  // 36 mV low
    read(4166);
    read(4166);
    CHECK_EQ(shown(), std::string("CE 100"));
    CHECK_EQ(battery::version(), before);
    boot(3900);
    hold(3900, 6);
    read(3960);  // 60 mV high
    read(3900);
    read(3900);
    CHECK_EQ(shown(), std::string("-- 70"));
}

// On the cable a reading wanders by +-3 mV, at most 9 mV from one sample to the
// next: an hour of it, charging and then full, never ends or starts a charge.
TEST(battery_noise_on_the_cable_never_ends_or_starts_a_charge) {
    boot(4100);
    hold(4100, 3);
    read(4161);
    read(4161);
    const int wander[] = {0, 3, -3, 6, -3, 0, 3, -6, 3, 0, -3, 3};
    for (int i = 0; i < 360; ++i) {
        read(4164 + wander[i % 12]);
        CHECK_MSG(battery::snapshot().charging, "charging ended at reading %d", i);
    }
    read(4140);
    read(4140);
    for (int i = 0; i < 360; ++i) {
        read(4140 + wander[i % 12]);
        CHECK_MSG(!battery::snapshot().charging && battery::snapshot().external, "%s at reading %d", shown().c_str(),
                  i);
    }
}

// --- The charge ends -------------------------------------------------------------------

// A charge from low: a larger lift (the older traces stepped 114 and 144 mV), the
// reading climbing with the cell to the charger's band, then the fall into the
// full one. The level never goes down on the way, and is 100 at the end.
TEST(battery_a_charge_from_low_ends_at_full) {
    boot(3800);
    hold(3800, 6);
    host::setUsbHost(true);
    read(3930);
    read(3930);
    CHECK_EQ(shown(), expect("CE", 3800));
    int last = battery::snapshot().percent;
    for (int mv = 3932; mv <= 4160; mv += 2) {
        read(mv + (mv / 2 % 3 - 1) * 3);
        const battery::Snapshot state = battery::snapshot();
        CHECK_MSG(state.charging && state.external, "%s at %d mV", shown().c_str(), mv);
        CHECK_MSG(state.percent >= last, "%d %% after %d %% at %d mV", state.percent, last, mv);
        last = state.percent;
    }
    hold(4161, 180);  // the charger holds the cell
    CHECK(battery::snapshot().charging);
    read(4143);  // 18 mV: from the charger's band into the full one
    read(4143);
    CHECK_EQ(shown(), std::string("-E 100"));
    hold(4142, 60);
    CHECK_EQ(shown(), std::string("-E 100"));
}

// A charge stopped short of full (the charger's timer, a thermal stop): the
// current's share of the lift goes and the reading falls, here to 40 mV (the
// cable's share) over the cell's 3810. The level stays where the charge left it.
// The host says the cable is still in; when it suspends, nothing tells it from
// an unplug, and the level then still does not rise.
TEST(battery_a_charger_stopped_short_of_full) {
    for (bool usb : {true, false}) {
        boot(3800);
        hold(3800, 3);
        host::setUsbHost(true);
        read(3930);
        read(3930);
        hold(3940, 30);
        const int charged = battery::snapshot().percent;
        CHECK_EQ(charged, battery::percentFromMillivolts(3810));
        host::setUsbHost(usb);
        read(3850);
        read(3850);
        hold(3850, 30);
        CHECK_EQ(battery::snapshot().percent, charged);
        CHECK(!battery::snapshot().charging);
        CHECK_EQ(battery::snapshot().external, usb);
    }
}

// The radio playing on the cable lifts the reading 15 mV, and its stop lets it
// down as much; one reading in the charger's band on the way up, then one 9 mV
// lower, is noise. Neither ends a charge.
TEST(battery_a_load_or_one_high_reading_while_charging_does_not_end_it) {
    boot(4100, true);
    hold(4100, 3);
    read(4164);
    read(4164);
    hold(4164, 12);
    hold(4179, 18);  // three minutes of radio
    hold(4164, 12);  // it stops
    CHECK_EQ(shown(), std::string("CE 100"));
    boot(3800, true);
    hold(3800, 3);
    read(3930);
    read(3930);
    for (int mv = 3932; mv <= 4140; mv += 2) read(mv);
    read(4155);
    read(4155);
    read(4146);
    read(4146);
    hold(4146, 6);
    CHECK(battery::snapshot().charging);
}

// --- Booting on the cable --------------------------------------------------------------

// On a USB host: in the charger's band it charges, in the full band it is full.
// Between the two, at 4149 and 4152 mV (the readings come in 3 mV steps), full:
// charging taken for full ends with the next fall into the full band anyway, full
// taken for charging would hold the bolt until the cable moves.
TEST(battery_boot_on_a_usb_host_by_band) {
    boot(4164, true);
    CHECK_EQ(shown(), std::string("CE 100"));
    read(4164);
    read(4142);
    read(4142);
    CHECK_EQ(shown(), std::string("-E 100"));
    for (int mv : {4137, 4140, 4146, 4149, 4152}) {
        boot(mv, true);
        hold(mv, 60);
        CHECK_MSG(shown() == "-E 100", "%s booted at %d mV", shown().c_str(), mv);
    }
    boot(4155, true);
    CHECK(battery::snapshot().charging);
}

// On a USB host under the full band. Under the recharge threshold the charger
// must be charging; the level is read under the lift. Between it and the full band
// the charger may have stopped long ago, or be charging a low cell: external, no
// bolt, and the level under the cable's lift.
TEST(battery_boot_on_a_usb_host_below_full) {
    boot(3800, true);
    CHECK_EQ(shown(), expect("CE", 3734));
    boot(3999, true);
    CHECK(battery::snapshot().charging);
    boot(4000, true);
    CHECK_EQ(shown(), expect("-E", 3960));
    boot(4100, true);
    hold(4100, 60);
    CHECK_EQ(shown(), expect("-E", 4060));
}

// Without a host the voltage alone: the charger's band is a charge, the full band
// a full cell on the cable, anything under it the cell's own.
TEST(battery_boot_on_a_charger_without_data) {
    boot(4164);
    CHECK_EQ(shown(), std::string("CE 100"));
    boot(4140);
    hold(4140, 60);
    CHECK_EQ(shown(), std::string("-E 100"));
    boot(4125);
    CHECK_EQ(shown(), std::string("-- 100"));
    boot(3800);
    hold(3800, 6);
    CHECK_EQ(shown(), std::string("-- 53"));
}

// The host may enumerate after the first reading: the level read without the lift
// is read again when it shows.
TEST(battery_a_host_that_enumerates_late) {
    boot(3800);
    CHECK_EQ(shown(), std::string("-- 53"));
    host::setUsbHost(true);
    read(3800);
    read(3800);
    CHECK_EQ(shown(), expect("CE", 3734));
    boot(4140);
    host::setUsbHost(true);
    hold(4140, 6);
    CHECK_EQ(shown(), std::string("-E 100"));
}

// A computer that sleeps stops its start-of-frame packets and leaves VBUS in:
// nothing changes until the voltage says the cable came out. When it wakes, a
// full cell is still full.
TEST(battery_a_usb_host_that_suspends_leaves_the_cable_in) {
    boot(4100, true);
    hold(4100, 3);
    read(4164);
    read(4164);
    CHECK_EQ(shown(), std::string("CE 100"));
    host::setUsbHost(false);
    hold(4166, 30);
    CHECK_EQ(shown(), std::string("CE 100"));
    read(4142);
    read(4142);
    hold(4142, 30);
    CHECK_EQ(shown(), std::string("-E 100"));
    host::setUsbHost(true);
    hold(4142, 30);
    CHECK_EQ(shown(), std::string("-E 100"));
    // The host's flag drops for a sample now and then (the older traces): nothing.
    host::setUsbHost(false);
    read(4142);
    host::setUsbHost(true);
    hold(4142, 6);
    CHECK_EQ(shown(), std::string("-E 100"));
    // Charging from low with the host asleep: still charging, still external.
    boot(3800, true);
    hold(3800, 3);
    host::setUsbHost(false);
    for (int i = 0; i < 30; ++i) read(3800 + i);
    CHECK(battery::snapshot().charging && battery::snapshot().external);
}

// --- Low --------------------------------------------------------------------------------

TEST(battery_low_flag_has_hysteresis) {
    boot(3640);  // 15 %
    CHECK(!battery::snapshot().low);
    host::setBatteryMillivolts(3600);  // 10 %
    runFor(120000);
    CHECK(battery::snapshot().low);
    CHECK(battery::snapshot().lowPowerMode);
    CHECK(battery::lowPowerMode());
    svc::notify::Banner banner;
    CHECK(svc::notify::popBanner(banner));  // said once, also through Do Not Disturb
    CHECK(banner.critical);
    CHECK_EQ(banner.title, std::string("电量不足"));
    // Off the cable the level does not rise again; a charge brings it back up.
    host::setBatteryMillivolts(3620);
    runFor(120000);
    CHECK(battery::snapshot().low);
    host::setUsbHost(true);
    read(3680);
    read(3680);
    CHECK(battery::snapshot().charging && battery::snapshot().low);  // still 10..12 %
    hold(3720, 30);
    CHECK(battery::snapshot().percent >= 13);
    CHECK(!battery::snapshot().low);
    CHECK(!battery::lowPowerMode());
    CHECK(!svc::notify::popBanner(banner));
}

// A low cell on the cable stays low, with low power mode, until it has charged
// past the exit level; the banner that asks for a charger is not shown.
TEST(battery_low_while_charging) {
    boot(3660, true);  // 3594 mV under the lift: 10 %
    battery::Snapshot state = battery::snapshot();
    CHECK(state.charging && state.low && state.lowPowerMode);
    CHECK_EQ(state.percent, 10);
    svc::notify::Banner banner;
    CHECK(!svc::notify::popBanner(banner));
    for (int mv = 3665; mv <= 3720; mv += 5) read(mv);
    state = battery::snapshot();
    CHECK(state.charging && !state.low && !state.lowPowerMode);
    CHECK(state.percent >= 13);
    // Plugged in when already low: the flag stays, and nothing is said again.
    boot(3590);
    CHECK(battery::snapshot().low);
    CHECK(svc::notify::popBanner(banner));
    host::setUsbHost(true);
    read(3720);
    read(3720);
    CHECK(battery::snapshot().charging && battery::snapshot().low);
    CHECK(!svc::notify::popBanner(banner));
}

TEST(battery_low_power_mode_is_setting_or_low) {
    boot(3900);
    CHECK(!battery::lowPowerMode());
    settings::setBool(settings::key::kLowPower, true);
    CHECK(battery::lowPowerMode());
    CHECK(battery::snapshot().lowPowerMode);
    CHECK(!battery::snapshot().low);
}
