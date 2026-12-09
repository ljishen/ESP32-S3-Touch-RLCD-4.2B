// Battery level, charging detection and low power mode. Thread-safe.
#pragma once

#include <cstdint>
#include <vector>

namespace svc::battery {

struct Snapshot {
    bool valid = false;         // at least one reading succeeded
    int percent = 0;
    int millivolts = 0;
    bool charging = false;      // inferred from the voltage: the board has no charger status pin
    bool full = false;          // charging and at the top plateau
    bool low = false;           // <= 10 %, until it is back at >= 13 %
    bool lowPowerMode = false;  // the user's setting, or forced by `low`
};

inline constexpr int kHistorySamples = 144;  // 24 h, one every 10 minutes

// Takes the first reading and schedules the rest.
void begin();

Snapshot snapshot();
uint32_t version();
// Shortcut for services that only throttle themselves.
bool lowPowerMode();
// Percent over the last 24 h, oldest first, kHistorySamples entries, -1 where
// there is no reading (before boot: the history lives in RAM only).
std::vector<int> history();

// Resting-voltage discharge curve of the Li-ion cell, 0..100.
int percentFromMillivolts(int millivolts);

}  // namespace svc::battery
