#include "svc/battery.h"

#include <array>
#include <atomic>
#include <memory>
#include <mutex>

#include "hal/device.h"
#include "hal/hal.h"
#include "svc/settings.h"
#include "sys/runtime.h"

namespace svc::battery {

namespace {

constexpr uint32_t kIdleSampleMs = 60 * 1000;
constexpr uint32_t kWatchSampleMs = 5 * 1000;  // while a charger may be attached
constexpr uint32_t kHistoryStepMs = 10 * 60 * 1000;

// There is no charger status pin, so charging is read off the voltage. Plugging in
// lifts the terminal voltage at once and it stays up; unplugging drops it as fast.
constexpr int kRiseMillivolts = 35;
constexpr int kDropMillivolts = 30;
constexpr int kConfirmSamples = 2;  // the rise must still be there 10 s later
// Only a charger holds the cell this high: catches booting while already plugged in.
constexpr int kChargerMillivolts = 4170;
constexpr int kFullPercent = 96;
constexpr int kLowEnterPercent = 10;
constexpr int kLowExitPercent = 13;

// Resting voltage of a single Li-ion cell against remaining charge. The curve is
// flat in the middle and falls away below 3.6 V, which a straight line misreads
// by up to 20 points. 4.12 V is what this board reads on a full cell.
struct CurvePoint {
    int millivolts;
    int percent;
};
constexpr CurvePoint kCurve[] = {
    {3300, 0},  {3500, 5},  {3600, 10}, {3640, 15}, {3670, 20}, {3690, 25}, {3710, 30},
    {3730, 35}, {3750, 40}, {3770, 45}, {3790, 50}, {3810, 55}, {3840, 60}, {3870, 65},
    {3900, 70}, {3930, 75}, {3970, 80}, {4000, 85}, {4040, 90}, {4080, 95}, {4120, 100},
};

enum class Phase : uint8_t { OnBattery, Confirming, Charging };

struct State {
    Snapshot snapshot;
    Phase phase = Phase::OnBattery;
    int baselineMillivolts = 0;  // level before the rise that is being confirmed
    int confirmations = 0;
    std::array<int8_t, kHistorySamples> history;
    int historyNext = 0;

    State() { history.fill(-1); }
};

std::mutex gMutex;
State gState;
std::atomic<uint32_t> gVersion{0};
sys::TimerId gSampleTimer = 0;
sys::TimerId gHistoryTimer = 0;

void updatePhase(State& s, int millivolts) {
    const int previous = s.snapshot.millivolts;
    switch (s.phase) {
        case Phase::OnBattery:
            if (s.snapshot.valid && millivolts - previous >= kRiseMillivolts) {
                s.phase = Phase::Confirming;
                s.baselineMillivolts = previous;
                s.confirmations = 0;
            } else if (millivolts >= kChargerMillivolts) {
                s.phase = Phase::Charging;
            }
            break;
        case Phase::Confirming:
            if (millivolts - s.baselineMillivolts < kRiseMillivolts) {
                s.phase = Phase::OnBattery;  // a blip, e.g. a load switching off
            } else if (++s.confirmations >= kConfirmSamples) {
                s.phase = Phase::Charging;
            }
            break;
        case Phase::Charging:
            // A full cell relaxing after the charger stops sinks slowly; only a step
            // between two samples means the cable was pulled.
            if (previous - millivolts >= kDropMillivolts) s.phase = Phase::OnBattery;
            break;
    }
}

// Returns the delay until the next sample.
uint32_t ingest(bool ok, int millivolts) {
    std::lock_guard lock(gMutex);
    State& s = gState;
    if (ok) {
        updatePhase(s, millivolts);
        Snapshot& out = s.snapshot;
        out.valid = true;
        out.millivolts = millivolts;
        out.percent = percentFromMillivolts(millivolts);
        out.charging = s.phase == Phase::Charging;
        out.full = out.charging && out.percent >= kFullPercent;
        if (out.percent <= kLowEnterPercent) out.low = true;
        if (out.percent >= kLowExitPercent) out.low = false;
    }
    return s.phase == Phase::OnBattery ? kIdleSampleMs : kWatchSampleMs;
}

void sample() {
    struct Reading {
        bool ok = false;
        int millivolts = 0;
    };
    auto reading = std::make_shared<Reading>();
    sys::async([reading] { reading->ok = hal::battery::readMillivolts(reading->millivolts); },
               [reading] {
                   const uint32_t nextMs = ingest(reading->ok, reading->millivolts);
                   sys::cancel(gSampleTimer);
                   gSampleTimer = sys::after(nextMs, sample);
                   gVersion.fetch_add(1);
                   hal::wakeUi();
               });
}

void recordHistory() {
    std::lock_guard lock(gMutex);
    State& s = gState;
    s.history[s.historyNext] = s.snapshot.valid ? static_cast<int8_t>(s.snapshot.percent) : -1;
    s.historyNext = (s.historyNext + 1) % kHistorySamples;
}

}  // namespace

void begin() {
    {
        std::lock_guard lock(gMutex);
        gState = State{};
    }
    sys::cancel(gSampleTimer);
    sys::cancel(gHistoryTimer);
    gHistoryTimer = sys::every(kHistoryStepMs, recordHistory);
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

std::vector<int> history() {
    std::lock_guard lock(gMutex);
    std::vector<int> out;
    out.reserve(kHistorySamples);
    for (int i = 0; i < kHistorySamples; ++i) {
        out.push_back(gState.history[(gState.historyNext + i) % kHistorySamples]);
    }
    return out;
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
