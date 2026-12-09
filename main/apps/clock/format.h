// The Clock app's text and small computations, apart from the views so they can
// be tested on their own.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "svc/alarms.h"

namespace app::clock {

inline constexpr uint8_t kEveryDay = 0x7F, kWeekdays = 0x1F, kWeekend = 0x60;

// "每天" / "工作日" / "周末" / "周一 周三", and "永不" for an alarm that rings once.
// Bit 0 is Monday, as in svc::alarms::Alarm::repeat.
std::string repeatSummary(uint8_t repeat);
// "07:30"; in 12-hour form "上午 7:30" / "7:30 AM".
std::string timeOfDayText(int hour, int minute, bool use24h);
// The line under an alarm's time: its label ("闹钟" if it has none), then the
// repeat days if any.
std::string alarmSubtitle(const svc::alarms::Alarm& alarm);

// "00:07.25" (minutes, seconds, hundredths); from one hour on, "1:00:07.25".
std::string stopwatchText(uint32_t ms);

// Lap durations from the service's cumulative lap times, and which of them to
// mark: indices into `durations`, -1 while fewer than two laps are complete.
struct LapStats {
    std::vector<uint32_t> durations;
    int fastest = -1;
    int slowest = -1;
};
LapStats lapStats(const std::vector<uint32_t>& laps);

// The countdown as shown: whole seconds rounded up, so "0:00" appears only when
// the timer is done.
std::string timerText(uint32_t remainingMs);
// Three durations to offer under the wheels: the most recent ones, filled up with
// standard choices.
std::vector<uint32_t> timerPresets(const std::vector<uint32_t>& recent);

}  // namespace app::clock
