#include "svc/clock.h"

#include <atomic>
#include <memory>
#include <mutex>

#include "hal/device.h"
#include "hal/hal.h"
#include "hal/net.h"
#include "hal/storage.h"
#include "svc/settings.h"
#include "sys/runtime.h"

namespace svc::clock {

namespace {

constexpr int64_t kEarliestValidUtc = 1735689600;  // 2025-01-01T00:00:00Z
// For all three servers: the first query after joining a network also waits for DNS.
constexpr uint32_t kSyncTimeoutMs = 15000;
constexpr uint32_t kDailyMs = 24 * 60 * 60 * 1000;
// After a failed sync: sooner than the daily one, or a clock that is off stays off all day.
constexpr uint32_t kRetryMs = 5 * 60 * 1000;
constexpr const char* kStore = "clock";
constexpr const char* kRtcIsUtcKey = "rtc_utc";

std::mutex gMutex;
Snapshot gState;
std::atomic<uint32_t> gVersion{0};
sys::TimerId gDailyTimer = 0;
sys::TimerId gRetryTimer = 0;
sys::TimerId gMinuteTimer = 0;
// The earlier LVGL firmware (v2, v3) kept local time in the RTC. It holds UTC from the
// first time this firmware writes it, which this flag (also in the store) records.
// Delete when no device is expected to upgrade directly from it.
std::atomic<bool> gRtcIsUtc{false};

void changed() {
    gVersion.fetch_add(1);
    hal::wakeUi();
}

// The UI loop sleeps until the next timer, so this timer is what makes a resting
// screen notice the new minute. hal::clock counts whole seconds: if it fires a
// moment early the minute has not turned yet and it simply runs again a second later.
void armMinuteTimer() {
    sys::cancel(gMinuteTimer);
    const int64_t secondsLeft = 60 - (hal::clock::now() % 60 + 60) % 60;
    gMinuteTimer = sys::after(static_cast<uint32_t>(secondsLeft) * 1000, armMinuteTimer);
}

void writeRtc(int64_t utc) {
    if (hal::rtc::write(utc) && !gRtcIsUtc.exchange(true)) hal::kv::setInt(kStore, kRtcIsUtcKey, 1);
}

void setClock(int64_t utc) {
    hal::clock::set(utc);
    writeRtc(utc);
    // The clock is set from the UI thread or a worker; timers belong to the UI thread.
    sys::post(armMinuteTimer);
}

// The offset depends on the instant itself (daylight time), which is what is
// being asked for: take the offset at a first estimate less than a day off, which
// is right except inside the hour a transition skips or repeats.
int64_t utcFromLocal(const core::DateTime& localTime) {
    const core::Zone& where = zone();
    const int64_t estimate = core::fromCivil(localTime, core::utcOffsetSeconds(where, core::fromCivil(localTime)));
    return core::fromCivil(localTime, core::utcOffsetSeconds(where, estimate));
}

}  // namespace

void begin() {
    int64_t flag = 0;
    gRtcIsUtc = hal::kv::getInt(kStore, kRtcIsUtcKey, flag) && flag != 0;
    int64_t rtc = 0;
    if (hal::clock::now() != 0) {
        // The clock kept running through a restart (an update, a reset of all
        // settings): what the RTC holds can be replaced, whatever it meant.
        if (!gRtcIsUtc) writeRtc(hal::clock::now());
    } else if (hal::rtc::read(rtc)) {
        if (!gRtcIsUtc) {
            rtc = utcFromLocal(core::toCivil(rtc));
            writeRtc(rtc);
        }
        hal::clock::set(rtc);
    }
    {
        std::lock_guard lock(gMutex);
        gState = Snapshot{};
    }
    sys::cancel(gDailyTimer);
    sys::cancel(gRetryTimer);
    gRetryTimer = 0;
    gDailyTimer = sys::every(kDailyMs, onNetworkUp);
    armMinuteTimer();
    changed();
}

int64_t now() {
    return hal::clock::now();
}

bool valid() {
    return now() >= kEarliestValidUtc;
}

const core::Zone& zone() {
    return core::zoneById(settings::getString(settings::key::kTimeZone));
}

int utcOffsetSeconds() {
    return core::utcOffsetSeconds(zone(), now());
}

core::DateTime toLocal(int64_t utc) {
    return core::toCivil(utc, core::utcOffsetSeconds(zone(), utc));
}

core::DateTime local() {
    return toLocal(now());
}

void setManual(const core::DateTime& localTime) {
    setClock(utcFromLocal(localTime));
    changed();
}

void syncFromNetwork() {
    {
        std::lock_guard lock(gMutex);
        if (gState.syncing) return;
        gState.syncing = true;
    }
    changed();
    auto ok = std::make_shared<bool>(false);
    sys::async(
        [ok] {
            int64_t utc = 0;
            *ok = hal::sntp::query(utc, kSyncTimeoutMs);
            if (*ok) setClock(utc);
            {
                std::lock_guard lock(gMutex);
                gState.syncing = false;
                gState.lastSyncFailed = !*ok;
                if (*ok) gState.lastSyncUtc = utc;
            }
            changed();
        },
        [ok] {
            sys::cancel(gRetryTimer);
            gRetryTimer = *ok ? 0 : sys::after(kRetryMs, onNetworkUp);
        });
}

void onNetworkUp() {
    if (settings::getBool(settings::key::kTimeAuto)) syncFromNetwork();
}

std::string timeText() {
    return core::formatTime(local(), settings::getBool(settings::key::kTime24h));
}

std::string dateText() {
    return core::formatDate(local());
}

Snapshot snapshot() {
    std::lock_guard lock(gMutex);
    Snapshot copy = gState;
    copy.valid = valid();
    return copy;
}

uint32_t version() {
    return gVersion.load();
}

uint32_t minuteTick() {
    const int64_t utc = now();
    const int64_t localSeconds = utc + core::utcOffsetSeconds(zone(), utc);
    return static_cast<uint32_t>(localSeconds / 60);
}

}  // namespace svc::clock
