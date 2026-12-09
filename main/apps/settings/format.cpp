#include "apps/settings/format.h"

#include <algorithm>
#include <cstdio>

#include "core/datetime.h"
#include "core/l10n.h"

namespace app::settings {

std::string formatBytes(uint64_t bytes) {
    static constexpr const char* kUnits[] = {"B", "KB", "MB", "GB", "TB"};
    double value = static_cast<double>(bytes);
    int unit = 0;
    while (value >= 1024.0 && unit < 4) {
        value /= 1024.0;
        ++unit;
    }
    char text[24];
    // Small units carry no fraction: nobody reads tenths of a kilobyte.
    if (unit < 2 || value >= 100.0) {
        std::snprintf(text, sizeof text, "%.0f %s", value, kUnits[unit]);
    } else {
        std::snprintf(text, sizeof text, "%.1f %s", value, kUnits[unit]);
    }
    return text;
}

std::string timeOfDayText(int minutes, bool use24h) {
    minutes = ((minutes % 1440) + 1440) % 1440;
    core::DateTime time;
    time.hour = minutes / 60;
    time.minute = minutes % 60;
    std::string clock = core::formatTime(time, use24h);
    if (use24h) return clock;
    const char* period = core::periodName(time);
    return core::language() == core::Language::Chinese ? period + clock : clock + " " + period;
}

std::string periodEndText(int fromMinutes, int toMinutes, bool use24h) {
    std::string text = timeOfDayText(toMinutes, use24h);
    if (toMinutes > fromMinutes) return text;
    return std::string(L("次日 ", "Next day ")) + text;
}

std::string autoLockText(int seconds) {
    if (seconds <= 0) return L("永不", "Never");
    if (seconds < 60) return std::to_string(seconds) + L(" 秒", " seconds");
    int minutes = seconds / 60;
    return std::to_string(minutes) + (minutes == 1 ? L(" 分钟", " minute") : L(" 分钟", " minutes"));
}

std::string groupedCode(const std::string& code) {
    std::string out;
    for (size_t i = 0; i < code.size(); ++i) {
        if (i > 0 && i % 3 == 0 && code.size() - i >= 2) out += ' ';
        out += code[i];
    }
    return out;
}

int clampDay(int year, int month, int day) {
    return std::clamp(day, 1, core::daysInMonth(year, month));
}

std::string percentText(float fraction) {
    int percent = static_cast<int>(std::clamp(fraction, 0.0f, 1.0f) * 100.0f + 0.5f);
    return std::to_string(percent) + "%";
}

std::string signalText(int rssi) {
    return std::to_string(rssi) + " dBm";
}

}  // namespace app::settings
