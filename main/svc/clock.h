// Wall clock: where the time comes from (RTC, network, the user), the zone it is
// shown in, and the text screens draw. Thread-safe.
#pragma once

#include <cstdint>
#include <string>

#include "core/datetime.h"

namespace svc::clock {

struct Snapshot {
    bool valid = false;       // the wall clock holds a believable time
    bool syncing = false;     // a network query is in flight
    bool lastSyncFailed = false;
    int64_t lastSyncUtc = 0;  // 0 = not since boot
};

// Seeds the wall clock from the RTC if nothing set it yet, and schedules the
// daily network sync.
void begin();

int64_t now();  // UTC seconds, 0 while unset
bool valid();   // false until the clock reads 2025 or later
// Civil time in the zone chosen in settings.
core::DateTime local();
core::DateTime toLocal(int64_t utc);
int utcOffsetSeconds();
const core::Zone& zone();

// Sets clock and RTC from a civil time in the current zone.
void setManual(const core::DateTime& localTime);
// Asks the time servers, then sets clock and RTC. No-op while one is in flight.
void syncFromNetwork();
// Called by the network service when a connection comes up: syncs if the
// "set automatically" setting is on.
void onNetworkUp();

// Text honouring the 12/24-hour setting and the language.
std::string timeText();    // "09:05" or "9:05"
std::string periodText();  // "上午" / "AM"; empty in 24-hour mode
std::string dateText();    // "12月8日 星期二" / "Tue, Dec 8"

Snapshot snapshot();
uint32_t version();
// Changes exactly when the minute shown by timeText() changes (the minute rolls
// over, the clock is set, the zone changes). The service keeps a timer on the
// minute boundary, so an idle UI loop wakes up to notice.
uint32_t minuteTick();

}  // namespace svc::clock
