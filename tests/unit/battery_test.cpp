#include <string>

#include "platform/host/host.h"
#include "sim_run.h"
#include "svc/battery.h"
#include "svc/settings.h"
#include "test.h"

namespace battery = svc::battery;
namespace settings = svc::settings;

namespace {

void boot(int millivolts) {
    host::reset();
    settings::begin();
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

TEST(battery_reads_at_boot_and_every_minute) {
    boot(3790);
    battery::Snapshot state = battery::snapshot();
    CHECK(state.valid);
    CHECK_EQ(state.millivolts, 3790);
    CHECK_EQ(state.percent, 50);
    CHECK(!state.charging && !state.full && !state.low && !state.lowPowerMode);

    const uint32_t before = battery::version();
    host::setBatteryMillivolts(3770);
    runFor(59000);
    CHECK_EQ(battery::snapshot().percent, 50);
    CHECK_EQ(battery::version(), before);
    runFor(1000);
    CHECK_EQ(battery::snapshot().percent, 45);
    CHECK(battery::version() != before);
}

TEST(battery_keeps_the_last_reading_when_the_adc_fails) {
    host::reset();
    settings::begin();
    host::setBatteryMillivolts(0);  // the fake fails
    battery::begin();
    CHECK(!battery::snapshot().valid);
    host::setBatteryMillivolts(3900);
    runFor(60000);
    CHECK(battery::snapshot().valid);
    CHECK_EQ(battery::snapshot().percent, 70);
    host::setBatteryMillivolts(0);
    runFor(60000);
    CHECK(battery::snapshot().valid);
    CHECK_EQ(battery::snapshot().millivolts, 3900);
}

TEST(battery_detects_charging_from_a_sustained_rise) {
    boot(3800);
    host::setBatteryMillivolts(3860);  // the cable goes in
    runFor(60000);
    CHECK(!battery::snapshot().charging);  // seen once: could be a blip
    runFor(5000);
    CHECK(!battery::snapshot().charging);
    runFor(5000);
    CHECK(battery::snapshot().charging);  // still up 10 s later
    CHECK(!battery::snapshot().full);

    // While charging the voltage climbs and is watched every 5 s.
    host::setBatteryMillivolts(4100);
    runFor(5000);
    CHECK_EQ(battery::snapshot().millivolts, 4100);
    CHECK(battery::snapshot().charging);
    CHECK(battery::snapshot().full);
    // Relaxing a little at the top is not an unplug.
    host::setBatteryMillivolts(4085);
    runFor(5000);
    CHECK(battery::snapshot().charging);

    host::setBatteryMillivolts(4040);  // the cable comes out
    runFor(5000);
    CHECK(!battery::snapshot().charging);
    CHECK(!battery::snapshot().full);
    // Back to the slow cadence.
    host::setBatteryMillivolts(4030);
    runFor(59000);
    CHECK_EQ(battery::snapshot().millivolts, 4040);
    runFor(1000);
    CHECK_EQ(battery::snapshot().millivolts, 4030);
}

TEST(battery_ignores_a_blip) {
    boot(3800);
    host::setBatteryMillivolts(3850);
    runFor(60000);
    host::setBatteryMillivolts(3805);  // gone again at the first check
    runFor(5000);
    host::setBatteryMillivolts(3850);
    runFor(5000);
    CHECK(!battery::snapshot().charging);
    // A slow drift upwards (warming up) is not a charger either.
    for (int mv = 3810; mv <= 3900; mv += 10) {
        host::setBatteryMillivolts(mv);
        runFor(60000);
    }
    CHECK(!battery::snapshot().charging);
}

TEST(battery_on_the_charger_at_boot) {
    boot(4190);
    battery::Snapshot state = battery::snapshot();
    CHECK(state.charging);
    CHECK(state.full);
    CHECK_EQ(state.percent, 100);
    host::setBatteryMillivolts(4110);
    runFor(5000);
    state = battery::snapshot();
    CHECK(!state.charging);
    CHECK_EQ(state.percent, 99);
}

TEST(battery_low_flag_has_hysteresis) {
    boot(3640);  // 15 %
    CHECK(!battery::snapshot().low);
    host::setBatteryMillivolts(3600);  // 10 %
    runFor(60000);
    CHECK(battery::snapshot().low);
    CHECK(battery::snapshot().lowPowerMode);
    CHECK(battery::lowPowerMode());
    host::setBatteryMillivolts(3616);  // 12 %: not enough to leave
    runFor(60000);
    CHECK_EQ(battery::snapshot().percent, 12);
    CHECK(battery::snapshot().low);
    host::setBatteryMillivolts(3624);  // 13 %
    runFor(60000);
    CHECK_EQ(battery::snapshot().percent, 13);
    CHECK(!battery::snapshot().low);
    CHECK(!battery::lowPowerMode());
    host::setBatteryMillivolts(3610);  // 11 %: not low enough to enter
    runFor(60000);
    CHECK(!battery::snapshot().low);
}

TEST(battery_low_power_mode_is_setting_or_low) {
    boot(3900);
    CHECK(!battery::lowPowerMode());
    settings::setBool(settings::key::kLowPower, true);
    CHECK(battery::lowPowerMode());
    CHECK(battery::snapshot().lowPowerMode);
    CHECK(!battery::snapshot().low);
}

TEST(battery_history_covers_a_day) {
    boot(4000);  // 85 %
    std::vector<int> history = battery::history();
    CHECK_EQ(history.size(), size_t{battery::kHistorySamples});
    CHECK_EQ(history.back(), -1);

    runFor(600000);
    host::setBatteryMillivolts(3970);  // 80 %
    runFor(600000);
    history = battery::history();
    CHECK_EQ(history[battery::kHistorySamples - 3], -1);
    CHECK_EQ(history[battery::kHistorySamples - 2], 85);
    CHECK_EQ(history[battery::kHistorySamples - 1], 80);

    // After more than 24 h the oldest samples have been overwritten.
    host::setBatteryMillivolts(3900);  // 70 %
    runFor(25u * 3600 * 1000);
    history = battery::history();
    CHECK_EQ(history.front(), 70);
    CHECK_EQ(history.back(), 70);
}
