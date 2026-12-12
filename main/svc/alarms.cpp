#include "svc/alarms.h"

#include <algorithm>
#include <mutex>
#include <utility>

#include "core/json.h"
#include "core/l10n.h"
#include "core/utf8.h"
#include "hal/hal.h"
#include "hal/storage.h"
#include "svc/assistant.h"
#include "svc/audio.h"
#include "svc/clock.h"
#include "svc/notify.h"
#include "svc/settings.h"
#include "svc/sounds.h"
#include "sys/runtime.h"

namespace svc::alarms {
namespace {

namespace key = svc::settings::key;
using core::DateTime;

constexpr const char* kStore = "alarms";
constexpr const char* kLegacyStore = "alarm_v1";
// The list is kept as one string, and the store takes strings of up to 4000 bytes:
// an alarm without its label is under 80, a character of the label at most 6 (escaped).
static_assert(kMaxAlarms * (80 + kMaxLabelLength * 6) < 4000);
constexpr uint32_t kTickMs = 30000;   // longest gap between checks: bounds how late a clock change is noticed
constexpr int64_t kLateSeconds = 60;  // an alarm missed by less than this still goes off
constexpr int kChimeFromHour = 7, kChimeToHour = 22;

struct Waiting {
    Ringing ring;
    uint32_t at = 0;  // hal::millis() from when it may ring
};

struct Entry {
    Alarm alarm;
    int64_t firedMinute = -1;  // local minute it last went off (or was set) in: never twice in one
};

struct State {
    std::vector<Entry> alarms;
    Ringing ring;
    int ringHandle = 0;
    uint32_t ringSince = 0;
    bool ringStarted = false;  // since the last check, also when one handed over to the next
    // Rings to come: snoozed alarms, and alarms or the timer that went off while
    // something else rang. Each rings from its time on, once nothing else rings;
    // one whose alarm is changed or whose timer is reset is dropped.
    std::vector<Waiting> waiting;

    TimerState timerState = TimerState::Idle;
    uint32_t timerSeconds = 0;
    uint32_t timerEnd = 0;        // hal::millis() at zero, while Running
    uint32_t timerRemaining = 0;  // while Paused
    std::vector<uint32_t> presets;

    bool watchRunning = false;
    uint32_t watchBase = 0;   // elapsed before the current run
    uint32_t watchSince = 0;  // hal::millis() when the current run began
    std::vector<uint32_t> laps;

    int64_t chimedHour = -1;
};

std::mutex gMutex;
State g;
uint32_t gVersion = 0;
sys::TimerId gWake = 0;  // UI thread only

// Local civil time as seconds, so that alarm arithmetic is plain integer math and
// follows whatever the clock and the time zone setting currently say.
int64_t localSeconds(const DateTime& time) { return core::fromCivil(time); }

int32_t msUntil(uint32_t deadline) { return static_cast<int32_t>(deadline - hal::millis()); }

void bumpLocked() {
    ++gVersion;
    hal::wakeUi();
}

bool validTime(const Alarm& a) { return a.hour >= 0 && a.hour <= 23 && a.minute >= 0 && a.minute <= 59; }

bool saveAlarmsLocked() {
    core::Json list = core::Json::array();
    for (const Entry& e : g.alarms) {
        const Alarm& a = e.alarm;
        list.push(core::Json::object().set("id", a.id).set("h", a.hour).set("m", a.minute)
                      .set("rep", static_cast<int>(a.repeat)).set("label", a.label)
                      .set("on", a.enabled).set("snz", a.snooze));
    }
    return hal::kv::setString(kStore, "list", list.dump());
}

// The earlier LVGL firmware (v2, v3) had a single alarm that went off once: three small
// integers in a namespace of their own. Runs once: afterwards "list" exists. Delete when no
// device is expected to upgrade directly from it.
void importLegacyLocked() {
    int64_t enabled = 0, hour = 0, minute = 0;
    if (hal::kv::getInt(kLegacyStore, "enabled", enabled) && hal::kv::getInt(kLegacyStore, "hour", hour) &&
        hal::kv::getInt(kLegacyStore, "minute", minute)) {
        Alarm a;
        a.id = 1;
        a.hour = static_cast<int>(hour);
        a.minute = static_cast<int>(minute);
        a.enabled = enabled != 0;
        if (validTime(a)) g.alarms.push_back({a});
    }
    if (saveAlarmsLocked()) hal::kv::eraseAll(kLegacyStore);
}

void loadLocked() {
    std::string text;
    if (!hal::kv::getString(kStore, "list", text)) {
        importLegacyLocked();
    } else {
        const core::Json list = core::Json::parse(text);
        for (const core::Json& j : list.items()) {
            Alarm a;
            a.id = static_cast<int>(j["id"].asInt());
            a.hour = static_cast<int>(j["h"].asInt());
            a.minute = static_cast<int>(j["m"].asInt());
            a.repeat = static_cast<uint8_t>(j["rep"].asInt() & 0x7F);
            a.label = j["label"].asString();
            a.enabled = j["on"].asBool();
            a.snooze = j["snz"].asBool(true);
            if (a.id > 0 && g.alarms.size() < kMaxAlarms) g.alarms.push_back({a});
        }
    }
    if (hal::kv::getString(kStore, "presets", text)) {
        const core::Json list = core::Json::parse(text);
        for (const core::Json& j : list.items()) {
            if (g.presets.size() < 3) g.presets.push_back(static_cast<uint32_t>(j.asInt()));
        }
    }
}

// Stores an edited alarm. The minute it is set in counts as done, so an alarm set
// for the current minute waits for its next occurrence.
void placeLocked(Entry& entry, const Alarm& alarm) {
    entry.alarm = alarm;
    entry.alarm.repeat &= 0x7F;
    entry.alarm.label = core::utf8::truncate(alarm.label, kMaxLabelLength);
    entry.firedMinute = clock::valid() ? localSeconds(clock::local()) / 60 : -1;
    std::stable_sort(g.alarms.begin(), g.alarms.end(), [](const Entry& a, const Entry& b) {
        return a.alarm.hour * 60 + a.alarm.minute < b.alarm.hour * 60 + b.alarm.minute;
    });
    saveAlarmsLocked();
    bumpLocked();
}

// A snoozed or waiting alarm that is deleted, switched off or edited does not ring,
// and one that is ringing meanwhile (changed by voice) can only be stopped.
void cancelWaitingLocked(int id) {
    std::erase_if(g.waiting, [&](const Waiting& w) { return w.ring.alarmId == id; });
    if (g.ring.active && g.ring.alarmId == id) g.ring.canSnooze = false;
}

Entry* findLocked(int id) {
    const auto it = std::find_if(g.alarms.begin(), g.alarms.end(), [&](const Entry& e) { return e.alarm.id == id; });
    return it == g.alarms.end() ? nullptr : &*it;
}

// ---- Ringing -------------------------------------------------------------

constexpr int kLeastRingVolume = 40;

void startRingLocked(const Ringing& ring) {
    if (!g.ring.active) audio::beginInterruption();
    audio::setVolumeFloor(kLeastRingVolume);
    sounds::stop(g.ringHandle);
    g.ringHandle = sounds::playLoop(ring.kind == RingKind::Timer ? sounds::Sound::Timer : sounds::Sound::Alarm);
    g.ring = ring;
    g.ring.active = true;
    g.ringSince = hal::millis();
    g.ringStarted = true;
    bumpLocked();
}

// Starts the due ring that has waited longest, in place of whatever rings now.
// Returns whether one was due.
bool startDueLocked() {
    const auto due = std::min_element(g.waiting.begin(), g.waiting.end(),
                                      [](const Waiting& a, const Waiting& b) { return msUntil(a.at) < msUntil(b.at); });
    if (due == g.waiting.end() || msUntil(due->at) > 0) return false;
    const Ringing ring = due->ring;
    g.waiting.erase(due);
    startRingLocked(ring);
    return true;
}

void stopRingLocked() {
    if (!g.ring.active) return;
    if (g.ring.kind == RingKind::Timer && g.timerState == TimerState::Done) g.timerState = TimerState::Idle;
    // A ring that waits takes over directly: giving the audio back in between
    // would restart the radio for a moment.
    if (startDueLocked()) return;
    sounds::stop(g.ringHandle);
    g.ringHandle = 0;
    g.ring = {};
    audio::setVolumeFloor(0);
    audio::endInterruption();
    bumpLocked();
}

// Silences the timer's ring, whether it rings now or waits.
void endTimerRingLocked() {
    std::erase_if(g.waiting, [](const Waiting& w) { return w.ring.kind == RingKind::Timer; });
    if (g.ring.active && g.ring.kind == RingKind::Timer) stopRingLocked();
}

// The countdown in the status bar. While it runs, the shell asks for fresh text
// through the updater, which is called without notify's lock held.
void publishTimerLocked() {
    if (g.timerState == TimerState::Running) {
        notify::setActivity(notify::Activity::Timer, "timer", core::formatDuration(g.timerSeconds), [] {
            return core::formatDuration((snapshot().timer.remainingMs + 999) / 1000);
        });
    } else if (g.timerState == TimerState::Paused) {
        notify::setActivity(notify::Activity::Timer, "timer", core::formatDuration((g.timerRemaining + 999) / 1000));
    } else {
        notify::clearActivity(notify::Activity::Timer);
    }
}

// ---- The one periodic check (UI thread) ------------------------------------

// Does whatever is due, then sleeps until the next thing that can be: every
// deadline is rechecked against the clocks here, so waking early or late is safe.
void evaluate() {
    bool rang = false;
    {
        std::lock_guard lock(gMutex);
        int64_t wait = kTickMs;
        const auto wake = [&](int64_t ms) { wait = std::clamp<int64_t>(ms, 1, wait); };

        // What goes off joins the rings that wait; one rings at a time, and none is
        // cut short by another.
        if (g.ring.active && msUntil(g.ringSince + kAutoSilenceMs) <= 0) stopRingLocked();
        if (g.timerState == TimerState::Running && msUntil(g.timerEnd) <= 0) {
            g.timerState = TimerState::Done;
            g.waiting.push_back(
                {{true, RingKind::Timer, L("计时器", "Timer"), core::formatDuration(g.timerSeconds), false}, hal::millis()});
            publishTimerLocked();
        }

        const bool valid = clock::valid();
        DateTime local{};
        int64_t now = 0;
        if (valid) {
            const int64_t utc = clock::now();
            local = clock::toLocal(utc);
            now = localSeconds(local);
            // What the local clock read a minute ago, not a minute less than it reads
            // now: when it has just skipped an hour for daylight time, the alarms set
            // inside that hour are due, in the first minute after it.
            const DateTime from = clock::toLocal(utc - kLateSeconds + 1);
            for (Entry& e : g.alarms) {
                if (!e.alarm.enabled) continue;
                const int64_t due = localSeconds(nextFire(e.alarm, from));
                if (due <= now && now / 60 != e.firedMinute) {
                    e.firedMinute = now / 60;
                    if (e.alarm.repeat == 0) {
                        e.alarm.enabled = false;
                        saveAlarmsLocked();
                    }
                    g.waiting.push_back({{true, RingKind::Alarm, e.alarm.label,
                                          core::formatTime(core::toCivil(due), settings::getBool(key::kTime24h)),
                                          e.alarm.snooze, e.alarm.id},
                                         hal::millis()});
                }
                if (e.alarm.enabled) wake((localSeconds(nextFire(e.alarm, core::toCivil(now + 1))) - now) * 1000);
            }
        }
        if (!g.ring.active) startDueLocked();
        rang = std::exchange(g.ringStarted, false);

        // After the rings: the chime does not sound over one that has just started.
        if (valid && settings::getBool(key::kHourlyChime)) {
            const bool onTheHour = local.minute == 0 && local.hour >= kChimeFromHour && local.hour <= kChimeToHour;
            if (onTheHour && now / 3600 != g.chimedHour && !g.ring.active) sounds::play(sounds::Sound::Chime);
            if (local.minute == 0) g.chimedHour = now / 3600;
            wake((3600 - now % 3600) * 1000);
        }

        if (g.ring.active) {
            wake(msUntil(g.ringSince + kAutoSilenceMs));
        } else {
            for (const Waiting& w : g.waiting) wake(msUntil(w.at));
        }
        if (g.timerState == TimerState::Running) wake(msUntil(g.timerEnd));
        sys::cancel(gWake);
        gWake = sys::after(static_cast<uint32_t>(wait), evaluate);
    }
    // The alarm takes the speaker and the user's attention from a conversation.
    if (rang && assistant::inConversation()) assistant::dismiss();
}

// For changes made on any thread: timers belong to the UI thread.
void changed() { sys::post(evaluate); }

}  // namespace

DateTime nextFire(const Alarm& alarm, const DateTime& nowLocal) {
    DateTime fire = nowLocal;
    fire.hour = alarm.hour;
    fire.minute = alarm.minute;
    fire.second = 0;
    const int64_t now = localSeconds(nowLocal);
    // Today if the time is still ahead, else the following days; with repeat days,
    // the first of them that is selected (bit 0 = Monday, DateTime has 0 = Sunday).
    for (int ahead = 0; ahead <= 7; ++ahead) {
        DateTime candidate = fire;
        candidate.day += ahead;
        candidate = core::toCivil(localSeconds(candidate));
        const bool selected = alarm.repeat == 0 || (alarm.repeat >> ((candidate.weekday + 6) % 7) & 1) != 0;
        if (selected && localSeconds(candidate) >= now) return candidate;
    }
    return fire;  // not reached: one of eight consecutive days always qualifies
}

void begin() {
    sys::cancel(gWake);
    gWake = 0;
    {
        std::lock_guard lock(gMutex);
        sounds::stop(g.ringHandle);
        g = State{};
        loadLocked();
        bumpLocked();
    }
    evaluate();
}

Snapshot snapshot() {
    std::lock_guard lock(gMutex);
    Snapshot snap;
    for (const Entry& e : g.alarms) snap.alarms.push_back(e.alarm);
    snap.ringing = g.ring;
    snap.timer.state = g.timerState;
    snap.timer.durationSeconds = g.timerSeconds;
    snap.timer.presets = g.presets;
    if (g.timerState == TimerState::Running) snap.timer.remainingMs = static_cast<uint32_t>(std::max<int32_t>(msUntil(g.timerEnd), 0));
    if (g.timerState == TimerState::Paused) snap.timer.remainingMs = g.timerRemaining;
    snap.stopwatch.running = g.watchRunning;
    snap.stopwatch.elapsedMs = g.watchBase + (g.watchRunning ? hal::millis() - g.watchSince : 0);
    snap.stopwatch.laps = g.laps;
    return snap;
}

uint32_t version() {
    std::lock_guard lock(gMutex);
    return gVersion;
}

int add(const Alarm& alarm) {
    int id = 0;
    {
        std::lock_guard lock(gMutex);
        if (g.alarms.size() >= kMaxAlarms || !validTime(alarm)) return 0;
        for (const Entry& e : g.alarms) id = std::max(id, e.alarm.id);
        Alarm stored = alarm;
        stored.id = ++id;
        g.alarms.emplace_back();
        placeLocked(g.alarms.back(), stored);
    }
    changed();
    return id;
}

bool update(const Alarm& alarm) {
    {
        std::lock_guard lock(gMutex);
        Entry* entry = findLocked(alarm.id);
        if (entry == nullptr || !validTime(alarm)) return false;
        cancelWaitingLocked(alarm.id);
        placeLocked(*entry, alarm);
    }
    changed();
    return true;
}

bool remove(int id) {
    {
        std::lock_guard lock(gMutex);
        if (std::erase_if(g.alarms, [&](const Entry& e) { return e.alarm.id == id; }) == 0) return false;
        cancelWaitingLocked(id);
        saveAlarmsLocked();
        bumpLocked();
    }
    changed();
    return true;
}

bool setEnabled(int id, bool enabled) {
    {
        std::lock_guard lock(gMutex);
        Entry* entry = findLocked(id);
        if (entry == nullptr) return false;
        Alarm alarm = entry->alarm;
        alarm.enabled = enabled;
        if (!enabled) cancelWaitingLocked(id);
        placeLocked(*entry, alarm);
    }
    changed();
    return true;
}

Ringing ringing() {
    std::lock_guard lock(gMutex);
    return g.ring;
}

void stopRinging() {
    {
        std::lock_guard lock(gMutex);
        stopRingLocked();
        publishTimerLocked();
    }
    changed();
}

void snooze() {
    {
        std::lock_guard lock(gMutex);
        if (!g.ring.active || !g.ring.canSnooze) return;
        g.waiting.push_back({g.ring, hal::millis() + kSnoozeMs});
        stopRingLocked();
    }
    changed();
}

namespace timer {

void start(uint32_t seconds) {
    {
        std::lock_guard lock(gMutex);
        seconds = std::clamp<uint32_t>(seconds, 1, kMaxTimerSeconds);
        endTimerRingLocked();
        g.timerState = TimerState::Running;
        g.timerSeconds = seconds;
        g.timerEnd = hal::millis() + seconds * 1000;
        std::erase(g.presets, seconds);
        g.presets.insert(g.presets.begin(), seconds);
        if (g.presets.size() > 3) g.presets.resize(3);
        core::Json list = core::Json::array();
        for (uint32_t preset : g.presets) list.push(static_cast<int64_t>(preset));
        hal::kv::setString(kStore, "presets", list.dump());
        publishTimerLocked();
        bumpLocked();
    }
    changed();
}

void pause() {
    {
        std::lock_guard lock(gMutex);
        if (g.timerState != TimerState::Running) return;
        g.timerRemaining = static_cast<uint32_t>(std::max<int32_t>(msUntil(g.timerEnd), 0));
        g.timerState = TimerState::Paused;
        publishTimerLocked();
        bumpLocked();
    }
    changed();
}

void resume() {
    {
        std::lock_guard lock(gMutex);
        if (g.timerState != TimerState::Paused) return;
        g.timerEnd = hal::millis() + g.timerRemaining;
        g.timerState = TimerState::Running;
        publishTimerLocked();
        bumpLocked();
    }
    changed();
}

void cancel() {
    {
        std::lock_guard lock(gMutex);
        endTimerRingLocked();
        g.timerState = TimerState::Idle;
        publishTimerLocked();
        bumpLocked();
    }
    changed();
}

}  // namespace timer

namespace stopwatch {

void start() {
    std::lock_guard lock(gMutex);
    if (g.watchRunning) return;
    g.watchRunning = true;
    g.watchSince = hal::millis();
    bumpLocked();
}

void stop() {
    std::lock_guard lock(gMutex);
    if (!g.watchRunning) return;
    g.watchBase += hal::millis() - g.watchSince;
    g.watchRunning = false;
    bumpLocked();
}

void lap() {
    std::lock_guard lock(gMutex);
    if (!g.watchRunning || g.laps.size() >= kMaxLaps) return;
    g.laps.push_back(g.watchBase + hal::millis() - g.watchSince);
    bumpLocked();
}

void reset() {
    std::lock_guard lock(gMutex);
    g.watchRunning = false;
    g.watchBase = 0;
    g.laps.clear();
    bumpLocked();
}

}  // namespace stopwatch

}  // namespace svc::alarms
