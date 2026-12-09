// Indoor temperature and humidity: current reading and a 7-day history kept in
// a ring file on /data. Thread-safe.
#pragma once

#include <cstdint>
#include <vector>

namespace svc::climate {

enum class Comfort : uint8_t { Unknown, Comfortable, Cold, Hot, Dry, Humid };

struct Snapshot {
    bool valid = false;  // the last read succeeded
    float temperatureC = 0;
    float humidityPercent = 0;
    Comfort comfort = Comfort::Unknown;
};

enum class Range : uint8_t { Day, Week };

struct Point {
    bool valid = false;  // false = no data for this interval (off, or clock unset)
    float temperatureC = 0;
    float humidityPercent = 0;
};

struct Series {
    int64_t startUtc = 0;       // start of points[0]; 0 while the clock is unset
    int stepSeconds = 0;        // 600 for Day, 3600 for Week
    std::vector<Point> points;  // oldest first: 144 for Day, 168 for Week
    bool any = false;           // some point is valid; the extremes below apply
    float minTemperatureC = 0;
    float maxTemperatureC = 0;
    float minHumidityPercent = 0;
    float maxHumidityPercent = 0;
};

// Loads the history, takes the first reading and schedules the rest.
void begin();

Snapshot snapshot();
uint32_t version();
// The last 24 hours or 7 days, ending with the interval in progress.
Series history(Range range);

Comfort comfortOf(float temperatureC, float humidityPercent);
const char* comfortText(Comfort comfort);  // "舒适" / "Comfortable"; "" for Unknown

}  // namespace svc::climate
