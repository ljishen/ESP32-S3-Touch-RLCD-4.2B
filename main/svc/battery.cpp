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

// There is no charger status pin (the ETA6098's STAT only drives the CHG LED), so
// "charging" means what the LED shows, the charger pushing current into the cell,
// and is read off the voltage. While USB is in, the system runs from VBUS through
// D1 and the cell carries no load: a charging cell sits well above its resting
// voltage and the cable moves it in one step. A board trace (2 s medians): +144 mV
// within one sample at plug-in, -96 mV at unplug, medians within +-6 mV otherwise.
constexpr int kStepMillivolts = 60;
// The charger stopped (full) or the cable came out while the current was already
// small: the voltage sinks from where it peaked instead of stepping.
constexpr int kSettleMillivolts = 40;
// Only the first reading after boot, which has no earlier one to step from. In the
// trace the board read 4131..4170 mV while charging and at most 4044 mV on battery.
// Below it, a boot on the charger shows only through a USB host (hal::battery::usbHost).
constexpr int kChargerMillivolts = 4100;
// With VBUS in, a charger stopped on a full cell starts again once the cell sinks to
// its recharge threshold, about 100 mV under full (4.12 V read here): reading under
// this on a USB host, the charger is charging. Not measured on the board; between
// this and kChargerMillivolts a boot on the charger is not seen.
constexpr int kHostChargingMillivolts = 4000;
// The voltage cannot tell a full cell on USB, no longer charging, from a full one on
// battery. From here up (about 92 %) a cell counts as on USB, so the wake word keeps
// working on a desk; one unplugged full counts so too until it has sunk below.
constexpr int kExternalMillivolts = 4060;
// How far charging lifts the reading above the cell's resting voltage, for a boot
// already on the charger: the trace's plateau (4140) less the resting level (4017).
constexpr int kBootLiftMillivolts = 120;
// The board's median reading wanders by about +-6 mV, up to three points in the
// middle of the curve (4 mV a point). The level comes from a running average (a
// quarter of each new reading, about 40 s), which starts over at each step of the
// cable. Off the charger the level only falls, or rises once the average is this
// far above where it last set the level (a heavy load letting go), so it does not
// flicker between two values.
constexpr int kAverageShift = 2;  // weight of a new reading: 1 / (1 << shift)
constexpr int kRiseMillivolts = 15;
constexpr int kLowEnterPercent = 10;
constexpr int kLowExitPercent = 13;
// A redraw for a voltage change only when the two-decimal volts shown could change.
constexpr int kShownMillivolts = 10;

// Resting-voltage discharge curve of the Li-ion cell, 0..100. The curve is flat in
// the middle and falls away below 3.6 V, which a straight line misreads by up to
// 20 points. 4.12 V is what this board reads on a full cell.
struct CurvePoint {
    int millivolts;
    int percent;
};
constexpr CurvePoint kCurve[] = {
    {3300, 0},  {3500, 5},  {3600, 10}, {3640, 15}, {3670, 20}, {3690, 25}, {3710, 30},
    {3730, 35}, {3750, 40}, {3770, 45}, {3790, 50}, {3810, 55}, {3840, 60}, {3870, 65},
    {3900, 70}, {3930, 75}, {3970, 80}, {4000, 85}, {4040, 90}, {4080, 95}, {4120, 100},
};

enum class Phase : uint8_t { NotCharging, Rising, Charging };

struct State {
    Snapshot snapshot;
    Phase phase = Phase::NotCharging;
    // The average before the rise: the lift is measured from it, so an outlier just
    // before the cable goes in does not shrink the lift and raise the level while
    // charging. An outlier in the confirming reading still grows it: the level then
    // holds a few points low until the cell catches up.
    int baselineMillivolts = 0;
    int peakMillivolts = 0;      // highest average while charging
    int liftMillivolts = 0;      // charging's lift above the resting voltage
    int shownMillivolts = 0;     // the voltage at the last version bump
    int averageX16 = 0;          // running average of the readings, in 1/16 mV
    int levelMillivolts = 0;     // the average that last set the level
    bool stepped = false;        // a rise or charging was seen since boot
};

std::mutex gMutex;
State gState;
std::atomic<uint32_t> gVersion{0};
sys::TimerId gSampleTimer = 0;

void startCharging(State& s, int millivolts, int lift) {
    s.phase = Phase::Charging;
    s.peakMillivolts = millivolts;
    s.liftMillivolts = lift;
}

int average(const State& s) {
    return (s.averageX16 + 8) / 16;
}

// Returns true when charging ended without a step: the charger stopped (or the
// cable came out while the current was already small) and the cell is relaxing.
bool updatePhase(State& s, int millivolts, int priorAverage, bool usbHost) {
    const int previous = s.snapshot.millivolts;
    switch (s.phase) {
        case Phase::NotCharging:
            // A cable put in now steps, and its lift is measured. Without a step the
            // cable was in from boot: the host may enumerate after the first reading.
            // A charge that stopped short of full (the charger's timer or a thermal
            // stop) leaves VBUS in, so this holds only until the first step.
            if (s.snapshot.valid && millivolts - previous >= kStepMillivolts) {
                s.phase = Phase::Rising;
                s.baselineMillivolts = priorAverage;
            } else if (!s.stepped && ((usbHost && millivolts < kHostChargingMillivolts) ||
                                      (!s.snapshot.valid && millivolts >= kChargerMillivolts))) {
                startCharging(s, millivolts, kBootLiftMillivolts);
            }
            break;
        case Phase::Rising:
            // Still up a sample later: not a load letting go for a moment.
            if (millivolts - s.baselineMillivolts >= kStepMillivolts) {
                startCharging(s, millivolts, millivolts - s.baselineMillivolts);
            } else {
                s.phase = Phase::NotCharging;
            }
            break;
        case Phase::Charging:
            s.peakMillivolts = std::max(s.peakMillivolts, average(s));
            if (previous - millivolts >= kStepMillivolts) {
                s.phase = Phase::NotCharging;
            } else if (s.peakMillivolts - average(s) >= kSettleMillivolts) {
                s.phase = Phase::NotCharging;
                return true;
            }
            break;
    }
    return false;
}

// Returns whether what the snapshot shows changed.
bool ingest(bool ok, int millivolts, bool usbHost) {
    std::lock_guard lock(gMutex);
    State& s = gState;
    if (!ok) return false;
    const Snapshot before = s.snapshot;
    const int priorAverage = average(s);
    s.averageX16 = before.valid ? s.averageX16 + ((millivolts * 16 - s.averageX16) >> kAverageShift) : millivolts * 16;
    const Phase was = s.phase;
    const bool stepped = s.stepped;
    const bool settled = updatePhase(s, millivolts, priorAverage, usbHost);
    if (s.phase != Phase::NotCharging) s.stepped = true;
    // On the charger since boot: the level shown so far was read with the lift.
    const bool bootCharge = !stepped && s.phase == Phase::Charging;
    const bool unplugged = was == Phase::Charging && s.phase == Phase::NotCharging && !settled;
    if (unplugged || (was != Phase::Charging && s.phase == Phase::Charging)) s.averageX16 = millivolts * 16;
    Snapshot& out = s.snapshot;
    out.millivolts = millivolts;
    out.charging = s.phase == Phase::Charging;
    if (s.phase == Phase::Charging) {
        // The resting voltage under the lift measured when the cable went in, never
        // lower than before. Through the constant-voltage phase the reading holds still
        // while the real lift shrinks, so the level stalls below the charge it gains:
        // the voltage alone cannot say how much went in.
        const int resting = percentFromMillivolts(average(s) - s.liftMillivolts);
        out.percent = before.valid && !bootCharge ? std::max(before.percent, resting) : resting;
    } else if (s.phase == Phase::NotCharging) {
        // Charging ended by sinking: the cell relaxes from the charging voltage to its
        // resting one, and the level stays where charging left it until the average
        // falls below it. After an unplug step the level starts over from the reading.
        if (settled) s.levelMillivolts = average(s);
        const bool fresh = !before.valid || unplugged;
        const int now = percentFromMillivolts(average(s));
        if (fresh || now < before.percent || average(s) >= s.levelMillivolts + kRiseMillivolts) {
            out.percent = now;
            s.levelMillivolts = average(s);
        }
    }  // Rising: the level before the rise until it is confirmed either way
    out.external = out.charging || average(s) >= kExternalMillivolts;
    out.valid = true;
    if (out.percent <= kLowEnterPercent) out.low = true;
    if (out.percent >= kLowExitPercent) out.low = false;
    const bool changed = !before.valid || before.percent != out.percent || before.charging != out.charging ||
                         before.low != out.low || std::abs(millivolts - s.shownMillivolts) >= kShownMillivolts;
    if (changed) s.shownMillivolts = millivolts;
    return changed;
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
