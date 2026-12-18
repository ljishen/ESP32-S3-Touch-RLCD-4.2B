// Battery level, charging detection and low power mode. Thread-safe.
#pragma once

#include <cstdint>

namespace svc::battery {

struct Snapshot {
    bool valid = false;         // at least one reading succeeded
    int percent = 0;
    int millivolts = 0;         // updated when the reading moves by 10 mV or more
    // The charger is pushing current into the cell (its CHG LED is on), inferred
    // from the voltage: from a plug until the reading falls out of the charger's band.
    bool charging = false;
    // On the cable: charging, a USB host, or a reading only the cable gives (a full
    // cell resting on it). On a charger without data a charge from below 4131 mV
    // shows neither, nor does a charge stopped short of full, nor a full cell that
    // has sunk below 4131 mV on the cable (not measured: it held 4137 mV and up
    // for the 7 minutes recorded).
    bool external = false;
    bool low = false;           // <= 10 %, until it is back at >= 13 %
    bool lowPowerMode = false;  // the user's setting, or forced by `low`

    bool operator==(const Snapshot&) const = default;
};

// Takes the first reading and schedules the rest.
void begin();

Snapshot snapshot();
uint32_t version();
// Shortcut for services that only throttle themselves.
bool lowPowerMode();

// The level, 0..100, of a cell that reads this off the cable under the board's own load.
int percentFromMillivolts(int millivolts);

}  // namespace svc::battery
