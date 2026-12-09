// Chinese lunar calendar, solar terms and festivals for Gregorian dates in
// 1901..2099. Pure functions; text follows the language setting.
#pragma once

#include <string>

namespace core::lunar {

inline constexpr int kFirstYear = 1901;
inline constexpr int kLastYear = 2099;
inline constexpr int kSolarTermCount = 24;

struct Date {
    bool valid = false;     // false outside kFirstYear..kLastYear; the rest is then empty
    int year = 0;           // lunar year, which turns at 春节, not on January 1
    int month = 0;          // 1..12
    int day = 0;            // 1..30
    bool leap = false;      // in the leap month that follows `month`
    std::string yearName;   // "甲辰" / "Jiachen"
    const char* zodiac = "";     // "龙" / "Dragon"
    const char* monthName = "";  // "正月", "闰二月" / "Month 1", "Leap Month 2"
    const char* dayName = "";    // "初一", "廿九" / "1", "29"
    const char* solarTerm = "";  // "清明" / "Qingming", "" on other days
    const char* festival = "";   // "春节" / "Spring Festival", "" on other days
    // What a calendar cell shows under the day number: the festival, else the solar
    // term, else the month name on the first day of a lunar month, else the day name.
    const char* cellLabel = "";
};

Date fromGregorian(int year, int month, int day);

// Solar terms are numbered through the Gregorian year: 0 = 小寒 (early January),
// 1 = 大寒, 2 = 立春 ... 23 = 冬至. Term t falls in month t / 2 + 1.
int solarTermDay(int year, int term);
const char* solarTermName(int term);

}  // namespace core::lunar
