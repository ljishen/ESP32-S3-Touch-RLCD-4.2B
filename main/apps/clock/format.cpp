#include "apps/clock/format.h"

#include <algorithm>
#include <cstdio>

#include "core/datetime.h"
#include "core/l10n.h"

namespace app::clock {

std::string repeatSummary(uint8_t repeat) {
    repeat &= kEveryDay;
    if (repeat == 0) return L("永不", "Never");
    if (repeat == kEveryDay) return L("每天", "Every day");
    if (repeat == kWeekdays) return L("工作日", "Weekdays");
    if (repeat == kWeekend) return L("周末", "Weekends");
    std::string days;
    for (int bit = 0; bit < 7; ++bit) {
        if ((repeat >> bit & 1) == 0) continue;
        if (!days.empty()) days += ' ';
        days += core::weekdayShortName((bit + 1) % 7);  // core counts from Sunday
    }
    return days;
}

std::string timeOfDayText(int hour, int minute, bool use24h) {
    core::DateTime time;
    time.hour = hour;
    time.minute = minute;
    std::string text = core::formatTime(time, use24h);
    if (use24h) return text;
    const char* period = core::periodName(time);
    return core::language() == core::Language::Chinese ? std::string(period) + " " + text : text + " " + period;
}

std::string alarmSubtitle(const svc::alarms::Alarm& alarm) {
    std::string text = alarm.label.empty() ? L("闹钟", "Alarm") : alarm.label;
    if ((alarm.repeat & kEveryDay) != 0) text += L("，", ", ") + repeatSummary(alarm.repeat);
    return text;
}

std::string stopwatchText(uint32_t ms) {
    unsigned hundredths = ms / 10 % 100, seconds = ms / 1000 % 60, minutes = ms / 60000 % 60, hours = ms / 3600000;
    char text[24];
    if (hours > 0) {
        std::snprintf(text, sizeof text, "%u:%02u:%02u.%02u", hours, minutes, seconds, hundredths);
    } else {
        std::snprintf(text, sizeof text, "%02u:%02u.%02u", minutes, seconds, hundredths);
    }
    return text;
}

LapStats lapStats(const std::vector<uint32_t>& laps) {
    LapStats stats;
    uint32_t previous = 0;
    for (uint32_t lap : laps) {
        stats.durations.push_back(lap - previous);
        previous = lap;
    }
    if (laps.size() >= 2) {
        auto [low, high] = std::minmax_element(stats.durations.begin(), stats.durations.end());
        // All laps equal: nothing stands out.
        if (*low != *high) {
            stats.fastest = static_cast<int>(low - stats.durations.begin());
            stats.slowest = static_cast<int>(high - stats.durations.begin());
        }
    }
    return stats;
}

std::string timerText(uint32_t remainingMs) {
    return core::formatDuration((static_cast<int64_t>(remainingMs) + 999) / 1000);
}

std::vector<uint32_t> timerPresets(const std::vector<uint32_t>& recent) {
    std::vector<uint32_t> presets = recent;
    for (uint32_t standard : {300u, 600u, 900u}) {
        if (std::find(presets.begin(), presets.end(), standard) == presets.end()) presets.push_back(standard);
    }
    presets.resize(3);
    return presets;
}

}  // namespace app::clock
