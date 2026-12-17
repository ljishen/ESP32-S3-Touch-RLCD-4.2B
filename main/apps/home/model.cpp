#include "apps/home/model.h"

#include <cmath>
#include <cstdio>
#include <limits>

#include "core/datetime.h"
#include "core/l10n.h"

namespace app::home {

namespace {

namespace climate = svc::climate;

// One decimal, dropped when it is zero.
std::string trimmed(float value, const char* suffix) {
    char text[24];
    float tenths = std::round(value * 10);
    if (std::fmod(tenths, 10.0f) == 0) {
        std::snprintf(text, sizeof text, "%d%s", static_cast<int>(tenths / 10), suffix);
    } else {
        std::snprintf(text, sizeof text, "%.1f%s", static_cast<double>(tenths / 10), suffix);
    }
    return text;
}

std::string wholeDegrees(int celsius, bool fahrenheit) {
    return std::to_string(std::lround(toDisplay(static_cast<float>(celsius), fahrenheit))) + "°";
}

std::string noteFor(climate::Comfort comfort, bool fahrenheit) {
    switch (comfort) {
        case climate::Comfort::Comfortable: return L("温度和湿度都合适", "Good temperature and humidity");
        case climate::Comfort::Cold: return L("室温低于 ", "Below ") + wholeDegrees(kColdBelowC, fahrenheit);
        case climate::Comfort::Hot: return L("室温高于 ", "Above ") + wholeDegrees(kHotAboveC, fahrenheit);
        case climate::Comfort::Dry:
            return L("湿度低于 ", "Humidity below ") + std::to_string(kDryBelowPercent) + "%";
        case climate::Comfort::Humid:
            return L("湿度高于 ", "Humidity above ") + std::to_string(kHumidAbovePercent) + "%";
        case climate::Comfort::Unknown: break;
    }
    return "";
}

std::string rangeText(float low, float high, std::string (*format)(float)) {
    return std::string(L("最低 ", "Low ")) + format(low) + L("  最高 ", "  High ") + format(high);
}

bool sameValues(const std::vector<float>& a, const std::vector<float>& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (std::isnan(a[i]) != std::isnan(b[i]) || (!std::isnan(a[i]) && a[i] != b[i])) return false;
    }
    return true;
}

}  // namespace

float toDisplay(float celsius, bool fahrenheit) {
    return fahrenheit ? celsius * 9 / 5 + 32 : celsius;
}

std::string degrees(float value) {
    return trimmed(value, "°");
}

std::string percent(float value) {
    return trimmed(value, "%");
}

Reading describeReading(const climate::Snapshot& now, bool fahrenheit) {
    if (!now.valid) return {"--", "--", "", L("传感器没有读数", "No reading from the sensor")};
    Reading reading;
    char text[16];
    // A tenth of a Fahrenheit degree is finer than the sensor.
    const double steps = fahrenheit ? 1 : 10;
    const double shown = std::round(static_cast<double>(toDisplay(now.temperatureC, fahrenheit)) * steps) / steps;
    std::snprintf(text, sizeof text, fahrenheit ? "%.0f°" : "%.1f°", shown + 0.0);  // + 0.0: no "-0.0°"
    reading.temperature = text;
    reading.humidity = std::to_string(std::lround(now.humidityPercent)) + "%";
    reading.comfort = climate::comfortText(now.comfort);
    reading.note = noteFor(now.comfort, fahrenheit);
    return reading;
}

bool History::operator==(const History& other) const {
    return state == other.state && samples == other.samples && labels == other.labels &&
           temperatureRange == other.temperatureRange && humidityRange == other.humidityRange &&
           sameValues(temperature, other.temperature) && sameValues(humidity, other.humidity);
}

History describeHistory(const climate::Series& series, climate::Range range, bool fahrenheit,
                        int utcOffsetSeconds) {
    History history;
    if (series.startUtc == 0) {
        history.state = History::State::NoClock;
        return history;
    }
    const float gap = std::numeric_limits<float>::quiet_NaN();
    for (const climate::Point& point : series.points) {
        history.temperature.push_back(point.valid ? toDisplay(point.temperatureC, fahrenheit) : gap);
        history.humidity.push_back(point.valid ? point.humidityPercent : gap);
        if (point.valid) ++history.samples;
    }
    if (history.samples < kMinChartPoints) return history;
    history.state = History::State::Chart;
    history.temperatureRange = rangeText(toDisplay(series.minTemperatureC, fahrenheit),
                                         toDisplay(series.maxTemperatureC, fahrenheit), degrees);
    history.humidityRange = rangeText(series.minHumidityPercent, series.maxHumidityPercent, percent);

    // A label goes under the point whose interval holds the moment it names: every
    // sixth hour of a day, each noon of a week (so the name sits under its day).
    const bool day = range == climate::Range::Day;
    const int64_t period = day ? 6 * 3600 : 24 * 3600, phase = day ? 0 : 12 * 3600;
    for (int i = 0; i < static_cast<int>(series.points.size()); ++i) {
        int64_t local = series.startUtc + static_cast<int64_t>(i) * series.stepSeconds + utcOffsetSeconds;
        int64_t ahead = ((phase - local) % period + period) % period;
        if (ahead >= series.stepSeconds) continue;
        core::DateTime moment = core::toCivil(local + ahead);
        if (day) {
            char text[8];
            std::snprintf(text, sizeof text, "%02d:00", moment.hour);
            history.labels.push_back({i, text});
        } else {
            history.labels.push_back({i, core::weekdayShortName(moment.weekday)});
        }
    }
    return history;
}

}  // namespace app::home
