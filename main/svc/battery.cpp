#include "svc/battery.h"

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <iterator>
#include <memory>
#include <mutex>
#include <string>

#include "hal/device.h"
#include "hal/hal.h"
#include "core/l10n.h"
#include "svc/notify.h"
#include "svc/settings.h"
#include "sys/runtime.h"

namespace svc::battery {

namespace {

constexpr uint32_t kSampleMs = 10 * 1000;

// There is no charger status pin (the ETA6098's STAT only drives the CHG LED) and
// VBUS reaches no GPIO: the service has the cell's voltage and whether a USB host
// sends start-of-frame packets. While the cable is in, the system runs from VBUS
// through D1 and the cell carries no load. The constants come from board traces
// (tests/fixtures/battery, each row the median of 16 reads within 2 s, which
// hal::battery::readMillivolts now matches with one median of 80 samples);
// battery_test.cpp has the times the user saw the CHG LED go on and off.
//
// A plug lifts the reading in one sample: +63 and +69 mV on a nearly full cell
// under a light load, +114 and +144 mV under a heavy one. A charger put back on a
// full cell lifts it from where the unplug left it (4116..4119 mV after a few
// minutes, 4125..4131 in the first 75 s) to its band (4155 mV and up): 36 mV and
// more once the cell has relaxed, less before. A heavy load that
// stops on battery lifts it as much (the radio's unplug fell 66 mV more than an
// idle one), so a rise counts as a plug only with a USB host, or where only a
// cable reads (kCableMillivolts). On the cable a rise that is not a charge
// reached 15 mV (the radio playing).
constexpr int kStepMillivolts = 30;
// While the charger holds the cell the reading stays level or creeps up (to
// 4155..4179 mV); when it stops, the reading falls in one sample (27 and 21 mV
// under a light load, 12 mV in the older radio trace) and the cell then relaxes
// for minutes, to 4137..4146 mV on the cable. The charge ends at a fall of this
// much below the highest the average reached in the charge, or when the reading
// lands in the full band after the average was in the charger's, as the 12 mV
// fall did. Against the average itself the fall shrinks as the average follows it
// down: the 21 mV one was missed for 100 s at some sampling phases. Against the
// highest reading, noise and a load's lift would count: on the cable a reading
// moves by 9 mV at most from one sample to the next, and 15 mV with the radio.
constexpr int kEndMillivolts = 20;
constexpr int kChargingMillivolts = 4155;
constexpr int kFullMillivolts = 4146;
// Only a cable gives this much: a full cell read 4137 mV at least on it, and 4125
// mV at most off it under the board's own load, but for a few readings of 4131 in
// the 75 s after one unplug (loads_and_charge.csv). Readings come in 3 mV steps (the divider by
// three) and the older traces booted on the cable at 4131, so no threshold parts
// the two: external can show for a reading after an unplug.
constexpr int kCableMillivolts = 4131;
// Read at boot on a USB host and under this, the charger is charging: a charger
// stopped on a full cell starts again once the cell sinks to its recharge
// threshold, about 100 to 160 mV under full. Estimated from the charger family's
// datasheets, not measured on the board.
constexpr int kRechargeMillivolts = 4000;
// How far the cable lifts the reading above the cell's under the board's load:
// charging, as the plugs near full measured it (63, 69 mV); with the charge over,
// that less the end's fall (27 mV).
constexpr int kChargeLiftMillivolts = 66;
constexpr int kCableLiftMillivolts = 40;
// The level follows a running average (a quarter of each new reading, about
// 40 s), so that off the cable, where readings wander by +-9 mV, it does not step
// down on the low ones.
constexpr int kAverageShift = 2;  // weight of a new reading: 1 / (1 << shift)
constexpr int kLowEnterPercent = 10;
constexpr int kLowExitPercent = 13;
// Outside this the ADC or the divider failed: a cell the protection has not cut
// off reads above 2.5 V, and no charger takes it over 4.5 V. A reading near 0 mV
// would otherwise raise the low-battery banner and force low power mode.
constexpr int kPlausibleMinMillivolts = 2500;
constexpr int kPlausibleMaxMillivolts = 4500;
// The voltage is updated only when it moves this much: a redraw for less would
// mostly be for noise, and the page shows two decimals of volts.
constexpr int kShownMillivolts = 10;

// The cell's voltage under the board's own load against its level, 0..100. The
// curve is flat in the middle and falls away below 3.6 V, which a straight line
// misreads by up to 20 points. The top is this board's: a full cell read 4095 to
// 4125 mV for the first 8 minutes off the cable (100 %). Below that the points are
// a generic Li-ion curve, not measured here.
struct CurvePoint {
    int millivolts;
    int percent;
};
constexpr CurvePoint kCurve[] = {
    {3300, 0},  {3500, 5},  {3600, 10}, {3640, 15}, {3670, 20}, {3690, 25}, {3710, 30},
    {3730, 35}, {3750, 40}, {3770, 45}, {3790, 50}, {3810, 55}, {3840, 60}, {3870, 65},
    {3900, 70}, {3930, 75}, {3970, 80}, {4000, 85}, {4040, 90}, {4070, 95}, {4100, 100},
};

struct State {
    Snapshot snapshot;
    // The two readings before this one: each reading is the median of three, so
    // that one wild reading (the board gave one 21 mV low) moves nothing, and a
    // step shows a sample later, whole.
    int earlier[2] = {};
    bool earlierHost[2] = {};
    bool host = false;      // the host flag, the majority of the same three
    int averageX16 = 0;     // running average of the readings, in 1/16 mV
    int liftMillivolts = 0; // while charging: what the cable lifted the reading by
    int peakMillivolts = 0; // while charging: the highest average of the charge
};

std::mutex gMutex;
State gState;
std::atomic<uint32_t> gVersion{0};
sys::TimerId gSampleTimer = 0;

int median(int a, int b, int c) {
    return std::max(std::min(a, b), std::min(std::max(a, b), c));
}

// Returns whether what the snapshot shows changed.
bool ingest(bool ok, int raw, bool rawHost) {
    if (!ok || raw < kPlausibleMinMillivolts || raw > kPlausibleMaxMillivolts) return false;
    std::lock_guard lock(gMutex);
    State& s = gState;
    Snapshot& out = s.snapshot;
    const Snapshot before = out;
    if (!before.valid) {
        s.earlier[0] = s.earlier[1] = raw;
        s.earlierHost[0] = s.earlierHost[1] = rawHost;
        s.averageX16 = raw * 16;
    }
    const int millivolts = median(s.earlier[0], s.earlier[1], raw);
    const bool host = s.earlierHost[0] + s.earlierHost[1] + rawHost >= 2;
    s.earlier[0] = s.earlier[1];
    s.earlier[1] = raw;
    s.earlierHost[0] = s.earlierHost[1];
    s.earlierHost[1] = rawHost;
    const bool hostCame = host && !s.host;  // also at boot on a host
    s.host = host;

    const int average = (s.averageX16 + 8) / 16;
    bool restart = false;  // the average starts over: the cable moved the reading
    bool reread = false;   // the level is read again, not held
    if (!out.charging && millivolts - average >= kStepMillivolts && (host || millivolts >= kCableMillivolts)) {
        out.charging = true;
        s.liftMillivolts = millivolts - average;
        restart = true;
    } else if (!out.charging && (!before.valid || hostCame)) {
        // No step to go by: booted on the cable, or a host that enumerated late or
        // woke from suspend. In the charger's band it holds the cell; on a
        // host, under the recharge threshold it must be charging. In between on a
        // host, it may have stopped long ago or be charging a low cell: not shown.
        out.charging = millivolts >= kChargingMillivolts || (host && millivolts < kRechargeMillivolts);
        s.liftMillivolts = kChargeLiftMillivolts;
        reread = true;
    } else if (out.charging && (s.peakMillivolts - millivolts >= kEndMillivolts ||
                                (s.peakMillivolts >= kChargingMillivolts && millivolts <= kFullMillivolts))) {
        // The charger stopped, or the cable came out; the host flag and the level
        // the reading lands at below tell which. A host that only suspends stops its
        // packets and leaves the reading where it was.
        out.charging = false;
        restart = true;
    }
    s.averageX16 = restart ? millivolts * 16 : s.averageX16 + ((millivolts * 16 - s.averageX16) >> kAverageShift);
    s.peakMillivolts = out.charging ? std::max(s.peakMillivolts, (s.averageX16 + 8) / 16) : 0;

    out.external = out.charging || host || millivolts >= kCableMillivolts;
    const int lift = out.charging ? s.liftMillivolts : out.external ? kCableLiftMillivolts : 0;
    const int level = percentFromMillivolts((s.averageX16 + 8) / 16 - lift);
    // On the cable the cell only gains, off it it only loses: the lift shrinks as
    // the charge current tapers, and a load lowers the reading for a while.
    if (reread) {
        out.percent = level;
    } else {
        out.percent = out.external ? std::max(out.percent, level) : std::min(out.percent, level);
    }
    if (!before.valid || std::abs(millivolts - out.millivolts) >= kShownMillivolts) out.millivolts = millivolts;
    out.valid = true;
    if (out.percent <= kLowEnterPercent) out.low = true;
    if (out.percent >= kLowExitPercent) out.low = false;
    return out != before;
}

void sample() {
    struct Reading {
        bool ok = false;
        int millivolts = 0;
        bool usbHost = false;
    };
    auto reading = std::make_shared<Reading>();
    sys::async([reading] {
                   reading->ok = hal::battery::readMillivolts(reading->millivolts);
                   reading->usbHost = hal::battery::usbHost();
               },
               [reading] {
                   const bool wasLow = snapshot().low;
                   const bool changed = ingest(reading->ok, reading->millivolts, reading->usbHost);
                   if (const Snapshot now = snapshot(); now.low && !wasLow && !now.charging) {
                       notify::post({.icon = "battery",
                                     .title = L("电量不足", "Low Battery"),
                                     .message = L("剩余电量 ", "") + std::to_string(now.percent) +
                                                L("%，已开启低电量模式。", "% remaining. Low Power Mode is on."),
                                     .durationMs = 6000,
                                     .critical = true});
                   }
                   sys::cancel(gSampleTimer);
                   gSampleTimer = sys::after(kSampleMs, sample);
                   if (changed) {
                       gVersion.fetch_add(1);
                       hal::wakeUi();
                   }
               });
}

}  // namespace

void begin() {
    {
        std::lock_guard lock(gMutex);
        gState = State{};
    }
    sys::cancel(gSampleTimer);
    sample();
}

Snapshot snapshot() {
    Snapshot copy;
    {
        std::lock_guard lock(gMutex);
        copy = gState.snapshot;
    }
    copy.lowPowerMode = copy.low || settings::getBool(settings::key::kLowPower);
    return copy;
}

uint32_t version() {
    return gVersion.load();
}

bool lowPowerMode() {
    return snapshot().lowPowerMode;
}

int percentFromMillivolts(int millivolts) {
    const CurvePoint* upper = std::begin(kCurve);
    if (millivolts <= upper->millivolts) return 0;
    for (++upper; upper != std::end(kCurve); ++upper) {
        if (millivolts > upper->millivolts) continue;
        const CurvePoint* lower = upper - 1;
        const int span = upper->millivolts - lower->millivolts;
        // Rounded linear interpolation between the two neighbouring points.
        return lower->percent +
               ((millivolts - lower->millivolts) * (upper->percent - lower->percent) + span / 2) / span;
    }
    return 100;
}

}  // namespace svc::battery
