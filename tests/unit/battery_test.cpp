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
            char what[160];                                        \
            std::snprintf(what, sizeof what, __VA_ARGS__);         \
            test::fail(__FILE__, __LINE__, what);                  \
        }                                                          \
    } while (0)

namespace {

void boot(int millivolts) {
    host::reset();
    settings::begin();
    svc::notify::begin();
    host::setBatteryMillivolts(millivolts);
    battery::begin();
}

}  // namespace

TEST(battery_percent_follows_the_discharge_curve) {
    CHECK_EQ(battery::percentFromMillivolts(4200), 100);
    CHECK_EQ(battery::percentFromMillivolts(4120), 100);
    CHECK_EQ(battery::percentFromMillivolts(4100), 98);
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
    CHECK(!state.charging && !state.low && !state.lowPowerMode);

    const uint32_t before = battery::version();
    host::setBatteryMillivolts(3770);
    runFor(9000);
    CHECK_EQ(battery::snapshot().percent, 50);
    CHECK_EQ(battery::version(), before);
    runFor(1000);
    CHECK_EQ(battery::snapshot().millivolts, 3770);
    CHECK_EQ(battery::snapshot().percent, 49);  // the level follows an average
    CHECK(battery::version() != before);
    runFor(110000);
    CHECK_EQ(battery::snapshot().percent, 45);
}

TEST(battery_noise_does_not_flicker) {
    boot(3790);  // 50 %, a point every 4 mV here
    int changes = 0;
    int shown = battery::snapshot().percent;
    for (int round = 0; round < 5; ++round) {
        for (int mv : {3796, 3784, 3793, 3787, 3795, 3785}) {  // +-6 mV, as the board reads
            host::setBatteryMillivolts(mv);
            runFor(10000);
            if (battery::snapshot().percent != shown) {
                shown = battery::snapshot().percent;
                ++changes;
            }
        }
    }
    CHECK(changes <= 1);
    CHECK(shown == 49 || shown == 50);
    host::setBatteryMillivolts(3810);  // a heavy load let go: 20 mV up
    runFor(60000);
    CHECK(battery::snapshot().percent >= 54);
}

TEST(battery_keeps_the_last_reading_when_the_adc_fails) {
    host::reset();
    settings::begin();
    host::setBatteryMillivolts(0);  // the fake fails
    battery::begin();
    CHECK(!battery::snapshot().valid);
    host::setBatteryMillivolts(3900);
    runFor(10000);
    CHECK(battery::snapshot().valid);
    CHECK_EQ(battery::snapshot().percent, 70);
    host::setBatteryMillivolts(0);
    runFor(10000);
    CHECK(battery::snapshot().valid);
    CHECK_EQ(battery::snapshot().millivolts, 3900);
}

namespace {

struct TracePoint {
    uint32_t ms;
    int millivolts;
    bool usb;
};

// tests/fixtures/battery: traces a diagnostic build recorded on the board, every
// 2 s the median, lowest and highest of 32 ADC readings (in mV at the cell) and
// whether a USB host was attached.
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

}  // namespace

// Replays a board trace that starts on USB while charging, is unplugged at
// `unplugMs` (the host may flicker before, the voltage tells the moment) and plugged
// back in at `replugMs`; the level stays within [lowest, highest] throughout.
static void replay(const char* name, uint32_t unplugMs, uint32_t replugMs, int lowest, int highest) {
    const std::vector<TracePoint> trace = loadTrace(name);
    CHECK(trace.size() > 100);
    constexpr uint32_t kLatencyMs = 21000;  // one sample to see the step, one to confirm it
    boot(trace[0].millivolts);
    int lastPlugged = -1;
    int lastUnplugged = -1;
    for (size_t i = 1; i < trace.size(); ++i) {
        runFor(trace[i].ms - trace[i - 1].ms);
        host::setBatteryMillivolts(trace[i].millivolts);
        const uint32_t at = trace[i].ms;
        const battery::Snapshot state = battery::snapshot();
        if (at < unplugMs) {
            CHECK_MSG(state.charging, "%s: charging on USB at %u ms", name, unsigned(at));
            lastPlugged = state.percent;
        } else if (at >= unplugMs + 12000 && at < replugMs) {
            CHECK_MSG(!state.charging, "%s: on battery at %u ms", name, unsigned(at));
            CHECK_MSG(std::abs(state.percent - lastPlugged) <= 4, "%s: %d %% on battery, %d %% on USB just before",
                      name, state.percent, lastPlugged);
        } else if (at >= replugMs + kLatencyMs) {
            CHECK_MSG(state.charging, "%s: charging again at %u ms", name, unsigned(at));
            CHECK_MSG(state.percent <= lastUnplugged + 1, "%s: %d %% charging at %u ms, %d %% before the cable",
                      name, state.percent, unsigned(at), lastUnplugged);
        }
        if (at < replugMs) lastUnplugged = state.percent;
        CHECK_MSG(state.percent >= lowest && state.percent <= highest, "%s: %d %% at %u ms", name, state.percent,
                  unsigned(at));
    }
}

TEST(battery_follows_a_board_trace_of_unplug_and_replug) {
    replay("unplug_replug.csv", 100507, 507057, 86, 91);
}

// On battery from 188 s to 395 s (the radio playing; the reading holds at 4044 to
// 4053 mV), then on the charger, with the radio playing on USB from 950 s to 1070 s.
TEST(battery_follows_a_board_trace_with_the_radio_playing) {
    replay("unplug_radio_replug.csv", 188579, 394796, 86, 92);
}

TEST(battery_external_power_outlasts_the_charging) {
    boot(4017);
    CHECK(!battery::snapshot().external);
    host::setBatteryMillivolts(4160);  // the cable goes in
    runFor(60000);
    CHECK(battery::snapshot().external);
    host::setBatteryMillivolts(4115);  // full: the charger stops
    runFor(120000);
    CHECK(!battery::snapshot().charging);
    CHECK(battery::snapshot().external);
    host::setBatteryMillivolts(4050);  // the cable comes out
    runFor(120000);
    CHECK(!battery::snapshot().external);
}

TEST(battery_charging_ends_when_the_voltage_sinks_from_its_peak) {
    boot(4017);
    host::setBatteryMillivolts(4160);  // the cable goes in
    runFor(10000);
    CHECK(!battery::snapshot().charging);  // seen once: could be a load letting go
    CHECK_EQ(battery::snapshot().percent, 87);
    runFor(10000);
    CHECK(battery::snapshot().charging);
    // The charger stops: the cell relaxes towards its resting voltage, no step.
    for (int mv = 4155; mv >= 4125; mv -= 5) {
        host::setBatteryMillivolts(mv);
        runFor(10000);
        CHECK(battery::snapshot().charging);
    }
    const int charged = battery::snapshot().percent;
    host::setBatteryMillivolts(4110);
    runFor(60000);  // the average sinks 40 mV below its peak
    CHECK(!battery::snapshot().charging);
    // The level does not jump to the relaxing voltage's 100 %, and only falls as the
    // cell settles.
    CHECK_EQ(battery::snapshot().percent, charged);
    int last = charged;
    for (int mv = 4103; mv >= 4017; mv -= 7) {
        host::setBatteryMillivolts(mv);
        runFor(10000);
        CHECK(!battery::snapshot().charging);
        CHECK(battery::snapshot().percent <= last);
        last = battery::snapshot().percent;
    }
}

TEST(battery_an_outlier_reading_does_not_inflate_the_level_while_charging) {
    // The firmware's median of five reads within +-3 mV of the plateau with an
    // outlier up to 15 mV high about one time in twenty (60 readings on the board).
    boot(4044);
    for (int mv : {4041, 4047, 4044, 4041, 4047, 4044}) {
        host::setBatteryMillivolts(mv);
        runFor(10000);
    }
    host::setBatteryMillivolts(4058);  // an outlier just before the cable goes in
    runFor(10000);
    host::setBatteryMillivolts(4158);
    runFor(20000);
    CHECK(battery::snapshot().charging);
    for (int round = 0; round < 10; ++round) {
        for (int mv : {4158, 4161, 4155, 4158, 4173, 4158}) {
            host::setBatteryMillivolts(mv);
            runFor(10000);
        }
    }
    CHECK(battery::snapshot().charging);
    // The cell rests at 4044 mV (91 %) under the lift; a reading's error may add a point.
    CHECK(battery::snapshot().percent <= battery::percentFromMillivolts(4044) + 1);
}

TEST(battery_unplug_is_seen_in_one_sample) {
    boot(3900);
    host::setBatteryMillivolts(4040);
    runFor(20000);
    CHECK(battery::snapshot().charging);
    host::setBatteryMillivolts(3944);
    runFor(10000);
    CHECK(!battery::snapshot().charging);
}

TEST(battery_ignores_a_blip_and_a_load_letting_go) {
    boot(3800);
    host::setBatteryMillivolts(3870);
    runFor(10000);
    host::setBatteryMillivolts(3805);  // gone again at the next sample
    runFor(10000);
    CHECK(!battery::snapshot().charging);
    // Recovering after a heavy load stays under the step.
    host::setBatteryMillivolts(3850);
    runFor(30000);
    CHECK(!battery::snapshot().charging);
    // A slow drift upwards (warming up) is not a charger either.
    for (int mv = 3860; mv <= 3960; mv += 10) {
        host::setBatteryMillivolts(mv);
        runFor(10000);
    }
    CHECK(!battery::snapshot().charging);
}

TEST(battery_percent_while_charging_is_the_resting_level) {
    boot(3800);  // 53 %
    CHECK_EQ(battery::snapshot().percent, 53);
    host::setBatteryMillivolts(3950);
    runFor(20000);
    CHECK(battery::snapshot().charging);
    CHECK_EQ(battery::snapshot().percent, 53);  // not 78 %: the lift is not charge
    host::setBatteryMillivolts(3960);
    runFor(60000);
    CHECK_EQ(battery::snapshot().percent, 55);
    host::setBatteryMillivolts(3955);  // the lift shrinks as the current tapers
    runFor(10000);
    CHECK(battery::snapshot().charging);
    CHECK_EQ(battery::snapshot().percent, 55);
}

TEST(battery_on_the_charger_at_boot) {
    boot(4140);
    battery::Snapshot state = battery::snapshot();
    CHECK(state.charging);
    CHECK_EQ(state.percent, 88);  // 4140 less the lift, not 100 %
    boot(4050);
    CHECK(!battery::snapshot().charging);
}

// Under kChargerMillivolts a boot on the charger has no step to show it: a USB
// host says VBUS is in, and a cell not full on it is charging.
TEST(battery_on_a_usb_host_at_boot_charges_below_the_charger_reading) {
    boot(3800);
    host::setUsbHost(true);  // the host enumerates after the first reading
    runFor(10000);
    battery::Snapshot state = battery::snapshot();
    CHECK(state.charging);
    CHECK_EQ(state.percent, 23);  // 3800 less the lift: down from 53, read with it
    // Booted on a host from the start.
    host::reset();
    settings::begin();
    svc::notify::begin();
    host::setUsbHost(true);
    host::setBatteryMillivolts(3800);
    battery::begin();
    CHECK(battery::snapshot().charging);
    CHECK_EQ(battery::snapshot().percent, 23);
    // Nearly full on a host: maybe charged with the charger stopped, so not charging.
    boot(4080);
    host::setUsbHost(true);
    runFor(10000);
    CHECK(!battery::snapshot().charging);
    CHECK(battery::snapshot().external);
    // Rebooted after a charge, the cell sunk toward the charger's recharge threshold.
    boot(4040);
    host::setUsbHost(true);
    runFor(10000);
    CHECK(!battery::snapshot().charging);
    // No host: a charger without data cannot be seen.
    boot(3800);
    runFor(10000);
    CHECK(!battery::snapshot().charging);
}

// A host plugged in after boot on battery steps the reading in the sample it is seen:
// the lift is measured from that step, and the level does not move.
TEST(battery_a_usb_host_plugged_in_later_measures_the_lift) {
    boot(3800);
    runFor(30000);
    const int before = battery::snapshot().percent;
    host::setUsbHost(true);
    host::setBatteryMillivolts(3944);
    runFor(20000);
    CHECK(battery::snapshot().charging);
    CHECK_EQ(battery::snapshot().percent, before);
}

// A charge stopped short of full leaves the charger stopped on VBUS, the cell under
// kHostChargingMillivolts: the host says nothing more.
TEST(battery_a_usb_host_after_a_charge_does_not_restart_it) {
    boot(4017);
    host::setUsbHost(true);
    host::setBatteryMillivolts(4160);
    runFor(20000);
    CHECK(battery::snapshot().charging);
    host::setBatteryMillivolts(4110);
    runFor(60000);  // the average sinks 40 mV below its peak
    CHECK(!battery::snapshot().charging);
    host::setBatteryMillivolts(3950);
    runFor(60000);
    CHECK(!battery::snapshot().charging);
}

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
    host::setBatteryMillivolts(3620);  // 12..13 %: the level rises a clear 15 mV, still under 13 %
    runFor(120000);
    CHECK_EQ(battery::snapshot().percent, 12);
    CHECK(battery::snapshot().low);
    host::setBatteryMillivolts(3640);  // 15 %
    runFor(120000);
    CHECK(battery::snapshot().percent >= 13);
    CHECK(!battery::snapshot().low);
    CHECK(!battery::lowPowerMode());
    host::setBatteryMillivolts(3610);  // 11 %: not low enough to enter
    runFor(120000);
    CHECK(!battery::snapshot().low);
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
