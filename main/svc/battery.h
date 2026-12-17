// Battery level, charging detection and low power mode. Thread-safe.
#pragma once

#include <cstdint>

namespace svc::battery {

struct Snapshot {
    bool valid = false;         // at least one reading succeeded
    int percent = 0;
    int millivolts = 0;
    // The charger is pushing current into the cell (its CHG LED is on), inferred from
    // the voltage. Once it stops, a full cell on USB reads like one on battery.
    bool charging = false;
    // Charging, or so full that it may be on USB with the charger stopped: also true
    // while a full cell that was unplugged is above about 92 %.
    bool external = false;
    bool low = false;           // <= 10 %, until it is back at >= 13 %
    bool lowPowerMode = false;  // the user's setting, or forced by `low`
};

// Takes the first reading and schedules the rest.
void begin();

Snapshot snapshot();
uint32_t version();
// Shortcut for services that only throttle themselves.
bool lowPowerMode();

// Resting-voltage discharge curve of the Li-ion cell, 0..100.
int percentFromMillivolts(int millivolts);

}  // namespace svc::battery
