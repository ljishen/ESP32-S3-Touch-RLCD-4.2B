// Home app: the text of a reading and what a history becomes on the charts.
#include <cmath>
#include <string>

#include "apps/home/model.h"
#include "core/l10n.h"
#include "svc/climate.h"
#include "test.h"

using namespace app::home;
namespace climate = svc::climate;
using climate::Comfort;
using climate::Range;

namespace {

constexpr int64_t kMidnight = 1796688000;  // 2026-12-08T00:00:00Z, a Tuesday
constexpr int kShanghai = 8 * 3600;

climate::Snapshot reading(float temperature, float humidity) {
    return {true, temperature, humidity, climate::comfortOf(temperature, humidity)};
}

// `valid` points at the end of the range, rising by a tenth of a degree each.
climate::Series series(Range range, int valid, int64_t startUtc = kMidnight) {
    climate::Series s;
    s.startUtc = startUtc;
    s.stepSeconds = range == Range::Day ? 600 : 3600;
    s.points.resize(range == Range::Day ? 144 : 168);
    int first = static_cast<int>(s.points.size()) - valid;
    for (int i = first; i < static_cast<int>(s.points.size()); ++i) {
        s.points[i] = {true, 20.0f + 0.1f * (i - first), 40.0f + (i - first)};
    }
    s.any = valid > 0;
    s.minTemperatureC = 20.0f;
    s.maxTemperatureC = 20.0f + 0.1f * (valid - 1);
    s.minHumidityPercent = 40.0f;
    s.maxHumidityPercent = 40.0f + (valid - 1);
    return s;
}

struct English {
    English() { core::setLanguage(core::Language::English); }
    ~English() { core::setLanguage(core::Language::Chinese); }
};

}  // namespace

TEST(home_numbers_drop_a_zero_decimal) {
    CHECK_EQ(degrees(23.44f), std::string("23.4°"));
    CHECK_EQ(degrees(23.0f), std::string("23°"));
    CHECK_EQ(degrees(22.96f), std::string("23°"));
    CHECK_EQ(degrees(-0.5f), std::string("-0.5°"));
    CHECK_EQ(percent(45.5f), std::string("45.5%"));
    CHECK_EQ(percent(100.0f), std::string("100%"));
    CHECK(std::fabs(toDisplay(100, true) - 212) < 0.001f);
    CHECK(toDisplay(21.5f, false) == 21.5f);
}

TEST(home_reading_text) {
    core::setLanguage(core::Language::Chinese);
    Reading r = describeReading(reading(23.44f, 45.6f), false);
    CHECK_EQ(r.temperature, std::string("23.4°"));
    CHECK_EQ(r.humidity, std::string("46%"));
    CHECK_EQ(r.comfort, std::string("舒适"));
    CHECK_EQ(r.note, std::string("温度和湿度都合适"));
    // Celsius keeps its decimal so the width does not jump; Fahrenheit has none.
    CHECK_EQ(describeReading(reading(22.0f, 50), false).temperature, std::string("22.0°"));
    CHECK_EQ(describeReading(reading(23.4f, 50), true).temperature, std::string("74°"));
}

TEST(home_reading_without_sensor) {
    core::setLanguage(core::Language::Chinese);
    Reading r = describeReading(climate::Snapshot{}, false);
    CHECK_EQ(r.temperature, std::string("--"));
    CHECK_EQ(r.humidity, std::string("--"));
    CHECK(r.comfort.empty());
    CHECK_EQ(r.note, std::string("传感器没有读数"));
}

// The notes quote the limits; they must be the ones the service applies.
TEST(home_comfort_limits_match_the_service) {
    CHECK(climate::comfortOf(kColdBelowC - 0.1f, 50) == Comfort::Cold);
    CHECK(climate::comfortOf(kColdBelowC, 50) == Comfort::Comfortable);
    CHECK(climate::comfortOf(kHotAboveC + 0.1f, 50) == Comfort::Hot);
    CHECK(climate::comfortOf(kHotAboveC, 50) == Comfort::Comfortable);
    CHECK(climate::comfortOf(22, kDryBelowPercent - 0.1f) == Comfort::Dry);
    CHECK(climate::comfortOf(22, kDryBelowPercent) == Comfort::Comfortable);
    CHECK(climate::comfortOf(22, kHumidAbovePercent + 0.1f) == Comfort::Humid);
    CHECK(climate::comfortOf(22, kHumidAbovePercent) == Comfort::Comfortable);
}

TEST(home_comfort_notes) {
    core::setLanguage(core::Language::Chinese);
    CHECK_EQ(describeReading(reading(15, 50), false).note, std::string("室温低于 18°"));
    CHECK_EQ(describeReading(reading(15, 50), true).note, std::string("室温低于 64°"));
    CHECK_EQ(describeReading(reading(30, 50), false).note, std::string("室温高于 27°"));
    CHECK_EQ(describeReading(reading(30, 50), true).note, std::string("室温高于 81°"));
    CHECK_EQ(describeReading(reading(22, 20), false).note, std::string("湿度低于 30%"));
    CHECK_EQ(describeReading(reading(22, 80), false).note, std::string("湿度高于 70%"));
    English english;
    CHECK_EQ(describeReading(reading(15, 50), true).note, std::string("Below 64°"));
    CHECK_EQ(describeReading(reading(22, 80), false).note, std::string("Humidity above 70%"));
    CHECK_EQ(describeReading(reading(22, 50), false).comfort, std::string("Comfortable"));
}

TEST(home_history_needs_three_points) {
    for (Range range : {Range::Day, Range::Week}) {
        CHECK(describeHistory(series(range, 0), range, false, 0).state == History::State::Collecting);
        History two = describeHistory(series(range, 2), range, false, 0);
        CHECK(two.state == History::State::Collecting);
        CHECK_EQ(two.samples, 2);
        CHECK(two.labels.empty());
        CHECK(two.temperatureRange.empty());
        History three = describeHistory(series(range, kMinChartPoints), range, false, 0);
        CHECK(three.state == History::State::Chart);
        CHECK_EQ(three.samples, 3);
    }
}

TEST(home_history_without_clock) {
    climate::Series unset;
    unset.points.resize(144);
    History h = describeHistory(unset, Range::Day, false, 0);
    CHECK(h.state == History::State::NoClock);
    CHECK_EQ(h.samples, 0);
}

TEST(home_history_values_and_gaps) {
    core::setLanguage(core::Language::Chinese);
    History h = describeHistory(series(Range::Day, 10), Range::Day, false, 0);
    CHECK_EQ(h.temperature.size(), size_t{144});
    CHECK_EQ(h.humidity.size(), size_t{144});
    CHECK(std::isnan(h.temperature[0]) && std::isnan(h.humidity[133]));
    CHECK(std::fabs(h.temperature[134] - 20.0f) < 0.001f);
    CHECK(std::fabs(h.temperature[143] - 20.9f) < 0.001f);
    CHECK(std::fabs(h.humidity[143] - 49.0f) < 0.001f);
    CHECK_EQ(h.temperatureRange, std::string("最低 20°  最高 20.9°"));
    CHECK_EQ(h.humidityRange, std::string("最低 40%  最高 49%"));

    History f = describeHistory(series(Range::Day, 10), Range::Day, true, 0);
    CHECK(std::fabs(f.temperature[134] - 68.0f) < 0.001f);
    CHECK(std::fabs(f.humidity[143] - 49.0f) < 0.001f);
    CHECK_EQ(f.temperatureRange, std::string("最低 68°  最高 69.6°"));
}

TEST(home_day_labels_every_six_hours_local) {
    // The range starts at 08:00 in Shanghai: 12:00 is 24 points in.
    History h = describeHistory(series(Range::Day, 144), Range::Day, false, kShanghai);
    CHECK_EQ(h.labels.size(), size_t{4});
    CHECK(h.labels[0] == (AxisLabel{24, "12:00"}));
    CHECK(h.labels[1] == (AxisLabel{60, "18:00"}));
    CHECK(h.labels[2] == (AxisLabel{96, "00:00"}));
    CHECK(h.labels[3] == (AxisLabel{132, "06:00"}));
    // In UTC the first point is midnight itself.
    History utc = describeHistory(series(Range::Day, 144), Range::Day, false, 0);
    CHECK(utc.labels[0] == (AxisLabel{0, "00:00"}));
    CHECK_EQ(utc.labels.size(), size_t{4});
}

TEST(home_week_labels_name_each_noon) {
    core::setLanguage(core::Language::Chinese);
    // Hourly points that start ten minutes before the hour, as the service's do
    // whenever the week does not end on the hour.
    History h = describeHistory(series(Range::Week, 168, kMidnight - 600), Range::Week, false, 0);
    CHECK_EQ(h.labels.size(), size_t{7});
    CHECK(h.labels[0] == (AxisLabel{12, "周二"}));  // 11:50..12:50 holds noon
    CHECK(h.labels[1] == (AxisLabel{36, "周三"}));
    CHECK(h.labels[6] == (AxisLabel{156, "周一"}));
    English english;
    History en = describeHistory(series(Range::Week, 168, kMidnight), Range::Week, false, kShanghai);
    CHECK(en.labels[0] == (AxisLabel{4, "Tue"}));    // 12:00 in Shanghai is 04:00 UTC
    CHECK_EQ(en.labels.size(), size_t{7});
}

TEST(home_history_compares_gaps_as_equal) {
    History a = describeHistory(series(Range::Day, 10), Range::Day, false, 0);
    History b = describeHistory(series(Range::Day, 10), Range::Day, false, 0);
    CHECK(a == b);  // NaN gaps do not make a history differ from itself
    b.temperature[140] += 0.1f;
    CHECK(!(a == b));
    b = a;
    b.temperature[0] = 20.0f;  // a gap filled
    CHECK(!(a == b));
    CHECK(!(a == describeHistory(series(Range::Day, 11), Range::Day, false, 0)));
    CHECK(!(a == describeHistory(series(Range::Day, 10), Range::Day, true, 0)));
}
