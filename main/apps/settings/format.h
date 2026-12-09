// Text and arithmetic of the Settings screens that are pure functions of their
// arguments (and of the language, for text).
#pragma once

#include <cstdint>
#include <string>

namespace app::settings {

// "512 B", "640 KB", "1.9 MB", "7.4 GB": binary units, one decimal from MB up.
std::string formatBytes(uint64_t bytes);
// A time of day given in minutes after midnight: "22:00", or "下午10:00" /
// "10:00 PM" in 12-hour form.
std::string timeOfDayText(int minutes, bool use24h);
// The end of a period that starts at `fromMinutes`: prefixed with "次日" / "next
// day" when it is not later on the same day.
std::string periodEndText(int fromMinutes, int toMinutes, bool use24h);
// "30 秒", "2 分钟", "永不" for the auto-lock setting (0 = never).
std::string autoLockText(int seconds);
// A binding code in groups of three for reading aloud: "135 790".
std::string groupedCode(const std::string& code);
// `day` limited to the length of the month.
int clampDay(int year, int month, int day);
// "42%" for 0..1, clamped.
std::string percentText(float fraction);
// "-48 dBm".
std::string signalText(int rssi);

}  // namespace app::settings
