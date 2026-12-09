// What the Home screen shows, as text and numbers, derived from svc/climate. Kept
// apart from the views so it can be tested, and compared: the screen redraws only
// when this changes, not on every sensor reading.
#pragma once

#include <string>
#include <vector>

#include "svc/climate.h"

namespace app::home {

// The limits of "comfortable", as svc::climate::comfortOf applies them
// (temperature first). The note under the reading quotes them.
inline constexpr int kColdBelowC = 18;
inline constexpr int kHotAboveC = 27;
inline constexpr int kDryBelowPercent = 30;
inline constexpr int kHumidAbovePercent = 70;

// A curve needs this many recorded points (30 minutes of a day, 3 hours of a week).
inline constexpr int kMinChartPoints = 3;

float toDisplay(float celsius, bool fahrenheit);
// "23.4°", "23°" for whole values; "46%", "45.5%".
std::string degrees(float value);
std::string percent(float value);

struct Reading {
    std::string temperature;  // "23.4°", whole degrees in Fahrenheit ("74°"), "--" without a reading
    std::string humidity;     // "46%", "--"
    std::string comfort;      // "舒适"; empty without a reading
    std::string note;         // one line saying why
    bool operator==(const Reading&) const = default;
};
Reading describeReading(const svc::climate::Snapshot& now, bool fahrenheit);

struct AxisLabel {
    int index;
    std::string text;
    bool operator==(const AxisLabel&) const = default;
};

struct History {
    enum class State : uint8_t { Chart, Collecting, NoClock };
    State state = State::Collecting;
    int samples = 0;                  // points that hold data
    std::vector<float> temperature;   // one per point, in the display unit; NaN = no data
    std::vector<float> humidity;
    std::vector<AxisLabel> labels;    // Day: 00:00, 06:00, ...; Week: a weekday under each noon
    std::string temperatureRange;     // "最低 21.3°  最高 24.8°"
    std::string humidityRange;
    bool operator==(const History& other) const;  // gaps compare equal
};
// `utcOffsetSeconds` places the labels in local time.
History describeHistory(const svc::climate::Series& series, svc::climate::Range range, bool fahrenheit,
                        int utcOffsetSeconds);

}  // namespace app::home
