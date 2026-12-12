// Alarms, the countdown timer, the stopwatch, the hourly chime, and the ringing
// state that alarms and the timer share. Thread-safe.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "core/datetime.h"

namespace svc::alarms {

inline constexpr size_t kMaxAlarms = 12;
inline constexpr size_t kMaxLabelLength = 24;  // characters; add() and update() cut a longer label
inline constexpr size_t kMaxLaps = 99;
inline constexpr uint32_t kSnoozeMs = 9 * 60 * 1000;
inline constexpr uint32_t kAutoSilenceMs = 10 * 60 * 1000;
inline constexpr uint32_t kMaxTimerSeconds = 24 * 3600 - 1;

struct Alarm {
    int id = 0;          // assigned by add()
    int hour = 7;
    int minute = 0;
    uint8_t repeat = 0;  // bit 0 = Monday ... bit 6 = Sunday; 0 = once, then it turns itself off
    std::string label;
    bool enabled = true;
    bool snooze = true;
};
// The first time at or after `nowLocal` at which the alarm would go off, as local
// civil time. Ignores `enabled`.
core::DateTime nextFire(const Alarm& alarm, const core::DateTime& nowLocal);

enum class RingKind : uint8_t { Alarm, Timer };
struct Ringing {
    bool active = false;
    RingKind kind = RingKind::Alarm;
    std::string label;      // may be empty
    std::string time;       // "07:30", or the timer's length "5:00"
    bool canSnooze = false;
    int alarmId = 0;        // 0 for the timer
};

enum class TimerState : uint8_t { Idle, Running, Paused, Done };
struct Timer {
    TimerState state = TimerState::Idle;
    uint32_t durationSeconds = 0;
    uint32_t remainingMs = 0;
    std::vector<uint32_t> presets;  // the last three durations, newest first
};

struct Stopwatch {
    bool running = false;
    uint32_t elapsedMs = 0;
    std::vector<uint32_t> laps;  // elapsed time at each lap, oldest first
};

struct Snapshot {
    std::vector<Alarm> alarms;  // by time of day
    Ringing ringing;
    Timer timer;
    Stopwatch stopwatch;
};

void begin();
Snapshot snapshot();
uint32_t version();

// Returns the new alarm's id, or 0 when the list is full or the time is invalid.
int add(const Alarm& alarm);
bool update(const Alarm& alarm);  // matched by id
bool remove(int id);
bool setEnabled(int id, bool enabled);

// One ring at a time: an alarm or the timer that goes off while another rings
// waits for that ring to end, then rings.
Ringing ringing();
void stopRinging();
void snooze();  // alarms that allow it: quiet now, ring again in nine minutes, or after whatever rings then

namespace timer {
void start(uint32_t seconds);
void pause();
void resume();
void cancel();
}  // namespace timer

namespace stopwatch {
void start();
void stop();
void lap();
void reset();
}  // namespace stopwatch

}  // namespace svc::alarms
