#include <cmath>
#include <cstdio>
#include <string>

#include "core/l10n.h"
#include "hal/storage.h"
#include "platform/host/host.h"
#include "sim_run.h"
#include "svc/battery.h"
#include "svc/climate.h"
#include "svc/settings.h"
#include "test.h"

namespace climate = svc::climate;
namespace settings = svc::settings;
using climate::Comfort;
using climate::Range;

namespace {

constexpr int64_t kMidnight = 1796688000;  // 2026-12-08T00:00:00Z, the start of a 10-minute slot
constexpr uint32_t kMinute = 60000;
constexpr size_t kFileBytes = 20 + 1008 * 4;

void boot(bool withClock = true) {
    host::reset();
    settings::begin();
    host::setBatteryMillivolts(3900);
    svc::battery::begin();
    if (withClock) host::setWallClock(kMidnight);
    host::setClimate(20.0f, 40.0f);
    climate::begin();
}

bool near(float a, float b) {
    return std::fabs(a - b) < 0.011f;
}

long fileSize() {
    std::FILE* file = std::fopen(hal::fs::path("/data/climate.bin").c_str(), "rb");
    if (file == nullptr) return -1;
    std::fseek(file, 0, SEEK_END);
    const long size = std::ftell(file);
    std::fclose(file);
    return size;
}

int validPoints(const climate::Series& series) {
    int count = 0;
    for (const climate::Point& point : series.points) count += point.valid ? 1 : 0;
    return count;
}

}  // namespace

TEST(climate_current_reading_and_comfort) {
    boot();
    climate::Snapshot state = climate::snapshot();
    CHECK(state.valid);
    CHECK(near(state.temperatureC, 20.0f));
    CHECK(near(state.humidityPercent, 40.0f));
    CHECK(state.comfort == Comfort::Comfortable);

    const uint32_t before = climate::version();
    host::setClimate(29.5f, 80.0f);
    runFor(59000);
    CHECK_EQ(climate::version(), before);
    runFor(1000);
    state = climate::snapshot();
    CHECK(near(state.temperatureC, 29.5f));
    CHECK(state.comfort == Comfort::Hot);
    CHECK(climate::version() != before);

    host::setClimate(0, 0, false);  // sensor stops answering
    runFor(kMinute);
    CHECK(!climate::snapshot().valid);
    CHECK(climate::snapshot().comfort == Comfort::Unknown);

    CHECK(climate::comfortOf(17.9f, 50) == Comfort::Cold);
    CHECK(climate::comfortOf(22, 29) == Comfort::Dry);
    CHECK(climate::comfortOf(22, 71) == Comfort::Humid);
    CHECK(climate::comfortOf(27, 70) == Comfort::Comfortable);
    CHECK_EQ(std::string(climate::comfortText(Comfort::Comfortable)), std::string("舒适"));
    CHECK_EQ(std::string(climate::comfortText(Comfort::Unknown)), std::string());
    core::setLanguage(core::Language::English);
    CHECK_EQ(std::string(climate::comfortText(Comfort::Humid)), std::string("Humid"));
    core::setLanguage(core::Language::Chinese);
}

TEST(climate_averages_ten_minutes_into_one_record) {
    boot();
    CHECK_EQ(fileSize(), -1L);  // nothing is written until a slot is complete
    runFor(4 * kMinute);        // readings at 0..4 min: 20.0 / 40
    host::setClimate(22.0f, 50.0f);
    runFor(5 * kMinute);        // readings at 5..9 min: 22.0 / 50
    CHECK_EQ(fileSize(), -1L);
    runFor(kMinute);            // the first reading of the next slot closes this one
    CHECK_EQ(fileSize(), static_cast<long>(kFileBytes));

    const climate::Series day = climate::history(Range::Day);
    CHECK_EQ(day.points.size(), size_t{144});
    CHECK_EQ(day.stepSeconds, 600);
    CHECK_EQ(day.startUtc, kMidnight + 600 - 143 * 600);
    CHECK_EQ(validPoints(day), 2);
    CHECK(day.points[142].valid);
    CHECK(near(day.points[142].temperatureC, 21.0f));
    CHECK(near(day.points[142].humidityPercent, 45.0f));
    CHECK(near(day.points[143].temperatureC, 22.0f));  // the slot in progress
    CHECK(day.any);
    CHECK(near(day.minTemperatureC, 21.0f));
    CHECK(near(day.maxTemperatureC, 22.0f));
    CHECK(near(day.minHumidityPercent, 45.0f));
    CHECK(near(day.maxHumidityPercent, 50.0f));
}

TEST(climate_history_survives_a_reboot_with_gaps) {
    boot();
    runFor(30 * kMinute);  // three complete slots, the fourth in progress
    CHECK_EQ(validPoints(climate::history(Range::Day)), 4);

    // Off for two hours: the slot in progress is lost, the rest is on /data.
    host::setWallClock(kMidnight + 30 * 60 + 2 * 3600);
    host::setClimate(25.0f, 60.0f);
    climate::begin();
    climate::Series day = climate::history(Range::Day);
    CHECK_EQ(validPoints(day), 4);
    CHECK(day.points[143].valid);
    CHECK(near(day.points[143].temperatureC, 25.0f));
    CHECK(!day.points[142].valid);
    CHECK(!day.points[131].valid);  // the lost slot
    CHECK(day.points[130].valid && day.points[129].valid && day.points[128].valid);
    CHECK(near(day.points[128].temperatureC, 20.0f));
    CHECK(!day.points[127].valid);
    CHECK(near(day.minTemperatureC, 20.0f));
    CHECK(near(day.maxTemperatureC, 25.0f));

    // The next completed slot is appended after the gap, and survives again.
    runFor(10 * kMinute);
    climate::begin();
    day = climate::history(Range::Day);
    CHECK_EQ(validPoints(day), 5);
    CHECK(day.points[142].valid);
    CHECK(near(day.points[142].temperatureC, 25.0f));
    CHECK(!day.points[141].valid);
}

TEST(climate_week_series_is_hourly) {
    boot();
    runFor(59 * kMinute);  // readings at 00:00..00:59
    host::setClimate(24.0f, 60.0f);
    runFor(71 * kMinute);
    const climate::Series week = climate::history(Range::Week);
    CHECK_EQ(week.points.size(), size_t{168});
    CHECK_EQ(week.stepSeconds, 3600);
    // Hours end with the slot in progress (02:10..02:20), so the last bucket covers
    // 01:20..02:20: all 24 degrees. The one before has 2 slots at 20 and 4 at 24.
    CHECK_EQ(week.startUtc, kMidnight + 2 * 3600 + 1200 - 168 * 3600);
    CHECK(near(week.points[167].temperatureC, 24.0f));
    CHECK(near(week.points[166].temperatureC, (20.0f * 4 + 24.0f * 2) / 6));
    CHECK(week.points[165].valid);
    CHECK(near(week.points[165].temperatureC, 20.0f));
    CHECK(!week.points[164].valid);
    CHECK(near(week.minHumidityPercent, 40.0f));
    CHECK(near(week.maxHumidityPercent, 60.0f));
}

TEST(climate_ring_holds_seven_days) {
    boot();
    // Eight days, one reading per slot, to wrap the ring without eight days of timers.
    for (int slot = 0; slot < 8 * 144; ++slot) {
        host::setWallClock(kMidnight + slot * 600);
        host::setClimate(10.0f + slot * 0.01f, 50.0f);
        runFor(kMinute);
    }
    CHECK_EQ(fileSize(), static_cast<long>(kFileBytes));
    climate::begin();
    const climate::Series week = climate::history(Range::Week);
    CHECK_EQ(validPoints(week), 168);
    const climate::Series day = climate::history(Range::Day);
    CHECK_EQ(validPoints(day), 144);
    CHECK(near(day.points[142].temperatureC, 10.0f + (8 * 144 - 2) * 0.01f));
    CHECK(near(week.minTemperatureC, 10.0f + (144 + 2.5f) * 0.01f));
}

TEST(climate_without_a_clock_keeps_no_history) {
    boot(false);
    runFor(30 * kMinute);
    CHECK(climate::snapshot().valid);
    CHECK_EQ(fileSize(), -1L);
    const climate::Series day = climate::history(Range::Day);
    CHECK_EQ(day.points.size(), size_t{144});
    CHECK_EQ(day.startUtc, int64_t{0});
    CHECK(!day.any);
    CHECK_EQ(validPoints(day), 0);
}

TEST(climate_ignores_a_damaged_file) {
    boot();
    runFor(20 * kMinute);
    std::FILE* file = std::fopen(hal::fs::path("/data/climate.bin").c_str(), "r+b");
    CHECK(file != nullptr);
    if (file == nullptr) return;
    std::fputc('X', file);  // break the magic
    std::fclose(file);
    host::setWallClock(kMidnight + 20 * 60);
    climate::begin();
    CHECK_EQ(validPoints(climate::history(Range::Day)), 1);  // only the reading just taken

    // A clock that was far in the future leaves records that are dropped.
    boot();
    host::setWallClock(kMidnight + 30 * 86400);
    runFor(20 * kMinute);
    host::setWallClock(kMidnight);
    runFor(20 * kMinute);
    climate::begin();
    const climate::Series day = climate::history(Range::Day);
    CHECK_EQ(validPoints(day), 3);  // two complete slots and the reading just taken
    CHECK(day.points[143].valid && day.points[142].valid && day.points[141].valid);
}

TEST(climate_samples_less_often_in_low_power_mode) {
    boot();
    settings::setBool(settings::key::kLowPower, true);
    host::setClimate(26.0f, 40.0f);
    runFor(4 * kMinute);
    CHECK(near(climate::snapshot().temperatureC, 20.0f));
    runFor(kMinute);
    CHECK(near(climate::snapshot().temperatureC, 26.0f));
    settings::setBool(settings::key::kLowPower, false);
    host::setClimate(21.0f, 40.0f);
    runFor(kMinute);
    CHECK(near(climate::snapshot().temperatureC, 21.0f));
}
