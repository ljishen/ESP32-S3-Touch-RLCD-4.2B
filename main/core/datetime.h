// Civil time, time zones and date/time text. Nothing here reads the system clock
// or the TZ environment: every function is a pure function of its arguments (and
// of the language setting, for text).
#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <string_view>

namespace core {

struct DateTime {
    int year = 1970;
    int month = 1;    // 1..12
    int day = 1;      // 1..31
    int hour = 0;
    int minute = 0;
    int second = 0;
    int weekday = 4;  // 0 = Sunday
};

bool isLeapYear(int year);
int daysInMonth(int year, int month);
int weekdayOf(int year, int month, int day);  // 0 = Sunday
// Days since 1970-01-01 in the proleptic Gregorian calendar.
int64_t daysFromCivil(int year, int month, int day);

// UTC epoch seconds <-> civil time at a fixed offset east of UTC.
DateTime toCivil(int64_t utc, int offsetSeconds = 0);
// Ignores `weekday`. Fields may be out of range (day 0, hour 25): they carry.
int64_t fromCivil(const DateTime& time, int offsetSeconds = 0);

// "2026-12-08" and "2026-12-08T09:05:00".
std::string isoDate(const DateTime& time);
std::string isoDateTime(const DateTime& time);
// Reads "YYYY-MM-DD", optionally followed by "THH:MM" or "THH:MM:SS"; anything
// after that (fractions, zone) is ignored. Fills weekday.
bool parseIso(std::string_view text, DateTime& out);

struct Zone {
    const char* id;      // "Asia/Shanghai"
    const char* cityZh;
    const char* cityEn;
    const char* posix;   // POSIX TZ rule, e.g. "CET-1CEST,M3.5.0,M10.5.0/3"
};
std::span<const Zone> zones();
// Falls back to Asia/Shanghai for an unknown id.
const Zone& zoneById(std::string_view id);
const char* cityName(const Zone& zone);
// Offset east of UTC in force at `utc`, evaluating the zone's POSIX rule.
int utcOffsetSeconds(const Zone& zone, int64_t utc);
// "UTC+8", "UTC-3:30".
std::string offsetLabel(int offsetSeconds);

// "09:05" in 24-hour form, "9:05" in 12-hour form (formatTimeOfDay adds the period).
std::string formatTime(const DateTime& time, bool use24h);
const char* periodName(const DateTime& time);  // "上午" / "AM"
// formatTime with the period in 12-hour form: "下午7:05", "7:05 PM".
std::string formatTimeOfDay(const DateTime& time, bool use24h);
// The same for minutes after midnight, wrapped into one day (an alarm, a Do Not
// Disturb period): 22 * 60 -> "22:00", "下午10:00", "10:00 PM".
std::string formatTimeOfDay(int minutes, bool use24h);
const char* weekdayName(int weekday);          // "星期二" / "Tuesday"
const char* weekdayShortName(int weekday);     // "周二" / "Tue"
const char* monthName(int month);              // "12月" / "December"
std::string formatDate(const DateTime& time);       // "12月8日 星期二" / "Tue, Dec 8"
std::string formatLongDate(const DateTime& time);   // "2026年12月8日" / "December 8, 2026"
std::string formatMonthYear(int year, int month);   // "2026年12月" / "December 2026"
// "1:05:09", "5:09", "0:09". Negative durations read as zero.
std::string formatDuration(int64_t seconds);

}  // namespace core
