#include "core/lunar.h"

#include <cstdint>
#include <iterator>

#include "core/datetime.h"
#include "core/l10n.h"

namespace core::lunar {

namespace {

// One entry per lunar year from 1900 (needed for January 1901) to 2099, in the
// packing every published table uses:
//   bits 0..3   which month is followed by a leap month, 0 for none
//   bits 4..15  month 1 (bit 15) .. month 12 (bit 4): set = 30 days, clear = 29
//   bit 16      the leap month has 30 days
constexpr int kTableFirstYear = 1900;
constexpr uint32_t kYears[] = {
    0x04bd8, 0x04ae0, 0x0a570, 0x054d5, 0x0d260, 0x0d950, 0x16554, 0x056a0, 0x09ad0, 0x055d2,  // 1900
    0x04ae0, 0x0a5b6, 0x0a4d0, 0x0d250, 0x1d255, 0x0b540, 0x0d6a0, 0x0ada2, 0x095b0, 0x14977,  // 1910
    0x04970, 0x0a4b0, 0x0b4b5, 0x06a50, 0x06d40, 0x1ab54, 0x02b60, 0x09570, 0x052f2, 0x04970,  // 1920
    0x06566, 0x0d4a0, 0x0ea50, 0x16a95, 0x05ad0, 0x02b60, 0x186e3, 0x092e0, 0x1c8d7, 0x0c950,  // 1930
    0x0d4a0, 0x1d8a6, 0x0b550, 0x056a0, 0x1a5b4, 0x025d0, 0x092d0, 0x0d2b2, 0x0a950, 0x0b557,  // 1940
    0x06ca0, 0x0b550, 0x15355, 0x04da0, 0x0a5b0, 0x14573, 0x052b0, 0x0a9a8, 0x0e950, 0x06aa0,  // 1950
    0x0aea6, 0x0ab50, 0x04b60, 0x0aae4, 0x0a570, 0x05260, 0x0f263, 0x0d950, 0x05b57, 0x056a0,  // 1960
    0x096d0, 0x04dd5, 0x04ad0, 0x0a4d0, 0x0d4d4, 0x0d250, 0x0d558, 0x0b540, 0x0b6a0, 0x195a6,  // 1970
    0x095b0, 0x049b0, 0x0a974, 0x0a4b0, 0x0b27a, 0x06a50, 0x06d40, 0x0af46, 0x0ab60, 0x09570,  // 1980
    0x04af5, 0x04970, 0x064b0, 0x074a3, 0x0ea50, 0x06b58, 0x05ac0, 0x0ab60, 0x096d5, 0x092e0,  // 1990
    0x0c960, 0x0d954, 0x0d4a0, 0x0da50, 0x07552, 0x056a0, 0x0abb7, 0x025d0, 0x092d0, 0x0cab5,  // 2000
    0x0a950, 0x0b4a0, 0x0baa4, 0x0ad50, 0x055d9, 0x04ba0, 0x0a5b0, 0x15176, 0x052b0, 0x0a930,  // 2010
    0x07954, 0x06aa0, 0x0ad50, 0x05b52, 0x04b60, 0x0a6e6, 0x0a4e0, 0x0d260, 0x0ea65, 0x0d530,  // 2020
    0x05aa0, 0x076a3, 0x096d0, 0x04afb, 0x04ad0, 0x0a4d0, 0x1d0b6, 0x0d250, 0x0d520, 0x0dd45,  // 2030
    0x0b5a0, 0x056d0, 0x055b2, 0x049b0, 0x0a577, 0x0a4b0, 0x0aa50, 0x1b255, 0x06d20, 0x0ada0,  // 2040
    0x14b63, 0x09370, 0x049f8, 0x04970, 0x064b0, 0x168a6, 0x0ea50, 0x06b20, 0x1a6c4, 0x0aae0,  // 2050
    0x092e0, 0x0d2e3, 0x0c960, 0x0d557, 0x0d4a0, 0x0da50, 0x05d55, 0x056a0, 0x0a6d0, 0x055d4,  // 2060
    0x052d0, 0x0a9b8, 0x0a950, 0x0b4a0, 0x0b6a6, 0x0ad50, 0x055a0, 0x0aba4, 0x0a5b0, 0x052b0,  // 2070
    0x0b273, 0x06930, 0x07337, 0x06aa0, 0x0ad50, 0x14b55, 0x04b60, 0x0a570, 0x054e4, 0x0d160,  // 2080
    0x0e968, 0x0d520, 0x0daa0, 0x16aa6, 0x056d0, 0x04ae0, 0x0a9d4, 0x0a2d0, 0x0d150, 0x0f252,  // 2090
};
// Lunar 1900-01-01 is Gregorian 1900-01-31, as days since 1970-01-01.
constexpr int64_t kTableFirstDay = -25537;

int leapMonthOf(int year) {
    return static_cast<int>(kYears[year - kTableFirstYear] & 0xF);
}

int leapMonthDays(int year) {
    if (leapMonthOf(year) == 0) return 0;
    return (kYears[year - kTableFirstYear] & 0x10000) != 0 ? 30 : 29;
}

int monthDays(int year, int month) {
    return (kYears[year - kTableFirstYear] & (0x10000u >> month)) != 0 ? 30 : 29;
}

int yearDays(int year) {
    int days = leapMonthDays(year);
    for (int month = 1; month <= 12; ++month) days += monthDays(year, month);
    return days;
}

// Solar terms by the century-constant method: day = floor(Y * 0.2422 + C) - leap
// days since the century began, with Y the years into the century. It is off by a
// day in the years listed below, where the term falls close to midnight.
struct Term {
    const char* zh;
    const char* en;
    double c20;  // 1901..2000
    double c21;  // 2001..2100
};
constexpr Term kTerms[kSolarTermCount] = {
    {"小寒", "Minor Cold", 6.11, 5.4055},
    {"大寒", "Major Cold", 20.84, 20.12},
    {"立春", "Start of Spring", 4.6295, 3.87},
    {"雨水", "Rain Water", 19.4599, 18.73},
    {"惊蛰", "Insects Awaken", 6.3826, 5.63},
    {"春分", "Spring Equinox", 21.4155, 20.646},
    {"清明", "Qingming", 5.59, 4.81},
    {"谷雨", "Grain Rain", 20.888, 20.1},
    {"立夏", "Start of Summer", 6.318, 5.52},
    {"小满", "Grain Buds", 21.86, 21.04},
    {"芒种", "Grain in Ear", 6.5, 5.678},
    {"夏至", "Summer Solstice", 22.2, 21.37},
    {"小暑", "Minor Heat", 7.928, 7.108},
    {"大暑", "Major Heat", 23.65, 22.83},
    {"立秋", "Start of Autumn", 8.35, 7.5},
    {"处暑", "End of Heat", 23.95, 23.13},
    {"白露", "White Dew", 8.44, 7.646},
    {"秋分", "Autumn Equinox", 23.822, 23.042},
    {"寒露", "Cold Dew", 9.098, 8.318},
    {"霜降", "Frost's Descent", 24.218, 23.438},
    {"立冬", "Start of Winter", 8.218, 7.438},
    {"小雪", "Minor Snow", 23.08, 22.36},
    {"大雪", "Major Snow", 7.9, 7.18},
    {"冬至", "Winter Solstice", 22.6, 21.94},
};

struct TermException {
    uint16_t year;
    uint8_t term;
    int8_t delta;
};
// From comparing the formula with the Hong Kong Observatory tables for 1901..2099.
constexpr TermException kTermExceptions[] = {
    {1902, 10, +1}, {1911, 8, +1},  {1912, 21, +1}, {1913, 17, +1}, {1914, 2, -1},  {1914, 23, +1},
    {1915, 4, -1},  {1917, 22, -1}, {1922, 13, +1}, {1923, 3, -1},  {1925, 12, +1}, {1942, 17, +1},
    {1947, 2, -1},  {1947, 23, +1}, {1948, 4, -1},  {1951, 23, +1}, {1978, 21, +1}, {1979, 1, +1},
    {1980, 23, +1}, {1982, 0, +1},  {1984, 23, +1}, {2002, 14, +1}, {2008, 9, +1},  {2016, 12, +1},
    {2019, 0, -1},  {2021, 23, -1}, {2026, 3, -1},  {2082, 1, +1},  {2089, 19, +1}, {2089, 20, +1},
};

int formulaTermDay(int year, int term) {
    const bool lastCentury = year <= 2000;
    const int y = lastCentury ? year - 1900 : year - 2000;
    // January and February come before the leap day, so the year's own leap day
    // has not shifted them yet.
    const int leapDays = term < 4 ? (y - 1) / 4 : y / 4;
    const double c = lastCentury ? kTerms[term].c20 : kTerms[term].c21;
    return static_cast<int>(y * 0.2422 + c) - leapDays;
}

struct Festival {
    int month;
    int day;
    const char* zh;
    const char* en;
};
constexpr Festival kLunarFestivals[] = {
    {1, 1, "春节", "Spring Festival"}, {1, 15, "元宵", "Lantern Festival"},
    {5, 5, "端午", "Dragon Boat"},     {7, 7, "七夕", "Qixi"},
    {8, 15, "中秋", "Mid-Autumn"},     {9, 9, "重阳", "Double Ninth"},
    {12, 8, "腊八", "Laba"},
};
constexpr Festival kGregorianFestivals[] = {
    {1, 1, "元旦", "New Year's Day"},   {2, 14, "情人节", "Valentine's Day"},
    {3, 8, "妇女节", "Women's Day"},    {5, 1, "劳动节", "Labour Day"},
    {6, 1, "儿童节", "Children's Day"}, {9, 10, "教师节", "Teachers' Day"},
    {10, 1, "国庆", "National Day"},    {12, 25, "圣诞", "Christmas"},
};

template <size_t N>
const char* festivalOn(const Festival (&table)[N], int month, int day) {
    for (const Festival& f : table) {
        if (f.month == month && f.day == day) return L(f.zh, f.en);
    }
    return "";
}

constexpr const char* kStemsZh[] = {"甲", "乙", "丙", "丁", "戊", "己", "庚", "辛", "壬", "癸"};
constexpr const char* kStemsEn[] = {"Jia", "Yi", "Bing", "Ding", "Wu", "Ji", "Geng", "Xin", "Ren", "Gui"};
constexpr const char* kBranchesZh[] = {"子", "丑", "寅", "卯", "辰", "巳",
                                       "午", "未", "申", "酉", "戌", "亥"};
constexpr const char* kBranchesEn[] = {"zi", "chou", "yin",  "mao", "chen", "si",
                                       "wu", "wei",  "shen", "you", "xu",   "hai"};
constexpr const char* kZodiacZh[] = {"鼠", "牛", "虎", "兔", "龙", "蛇",
                                     "马", "羊", "猴", "鸡", "狗", "猪"};
constexpr const char* kZodiacEn[] = {"Rat",   "Ox",   "Tiger",  "Rabbit",  "Dragon", "Snake",
                                     "Horse", "Goat", "Monkey", "Rooster", "Dog",    "Pig"};

constexpr const char* kMonthsZh[] = {"正月", "二月", "三月", "四月", "五月", "六月",
                                     "七月", "八月", "九月", "十月", "冬月", "腊月"};
constexpr const char* kLeapMonthsZh[] = {"闰正月", "闰二月", "闰三月", "闰四月", "闰五月", "闰六月",
                                         "闰七月", "闰八月", "闰九月", "闰十月", "闰冬月", "闰腊月"};
constexpr const char* kMonthsEn[] = {"Month 1", "Month 2", "Month 3", "Month 4",  "Month 5",  "Month 6",
                                     "Month 7", "Month 8", "Month 9", "Month 10", "Month 11", "Month 12"};
constexpr const char* kLeapMonthsEn[] = {
    "Leap Month 1", "Leap Month 2", "Leap Month 3", "Leap Month 4",  "Leap Month 5",  "Leap Month 6",
    "Leap Month 7", "Leap Month 8", "Leap Month 9", "Leap Month 10", "Leap Month 11", "Leap Month 12"};
constexpr const char* kDaysZh[] = {
    "初一", "初二", "初三", "初四", "初五", "初六", "初七", "初八", "初九", "初十",
    "十一", "十二", "十三", "十四", "十五", "十六", "十七", "十八", "十九", "二十",
    "廿一", "廿二", "廿三", "廿四", "廿五", "廿六", "廿七", "廿八", "廿九", "三十"};
constexpr const char* kDaysEn[] = {"1",  "2",  "3",  "4",  "5",  "6",  "7",  "8",  "9",  "10",
                                   "11", "12", "13", "14", "15", "16", "17", "18", "19", "20",
                                   "21", "22", "23", "24", "25", "26", "27", "28", "29", "30"};

}  // namespace

int solarTermDay(int year, int term) {
    if (year < kFirstYear || year > kLastYear || term < 0 || term >= kSolarTermCount) return 0;
    int day = formulaTermDay(year, term);
    for (const TermException& e : kTermExceptions) {
        if (e.year == year && e.term == term) day += e.delta;
    }
    return day;
}

const char* solarTermName(int term) {
    if (term < 0 || term >= kSolarTermCount) return "";
    return L(kTerms[term].zh, kTerms[term].en);
}

Date fromGregorian(int year, int month, int day) {
    Date out;
    if (year < kFirstYear || year > kLastYear || month < 1 || month > 12 || day < 1 ||
        day > daysInMonth(year, month)) {
        return out;
    }
    out.valid = true;

    // Walk whole lunar years, then months, from the first day of the table.
    int remaining = static_cast<int>(daysFromCivil(year, month, day) - kTableFirstDay);
    out.year = kTableFirstYear;
    for (int days = yearDays(out.year); remaining >= days; days = yearDays(out.year)) {
        remaining -= days;
        ++out.year;
    }
    const int leapMonth = leapMonthOf(out.year);
    int length = 0;
    for (out.month = 1;; ++out.month) {
        length = monthDays(out.year, out.month);
        if (remaining < length) break;
        remaining -= length;
        if (out.month == leapMonth) {
            length = leapMonthDays(out.year);
            if (remaining < length) {
                out.leap = true;
                break;
            }
            remaining -= length;
        }
    }
    out.day = remaining + 1;

    const bool chinese = language() == Language::Chinese;
    // 1984 was 甲子, the first of the sixty-year cycle, and a Rat year.
    const int cycle = ((out.year - 1984) % 60 + 60) % 60;
    out.yearName = chinese ? std::string(kStemsZh[cycle % 10]) + kBranchesZh[cycle % 12]
                           : std::string(kStemsEn[cycle % 10]) + kBranchesEn[cycle % 12];
    out.zodiac = chinese ? kZodiacZh[cycle % 12] : kZodiacEn[cycle % 12];
    out.monthName = chinese ? (out.leap ? kLeapMonthsZh : kMonthsZh)[out.month - 1]
                            : (out.leap ? kLeapMonthsEn : kMonthsEn)[out.month - 1];
    out.dayName = chinese ? kDaysZh[out.day - 1] : kDaysEn[out.day - 1];

    for (int term = (month - 1) * 2; term < month * 2; ++term) {
        if (solarTermDay(year, term) == day) out.solarTerm = solarTermName(term);
    }

    if (!out.leap) {
        out.festival = festivalOn(kLunarFestivals, out.month, out.day);
        // 除夕 is the last day of the year, the 29th or 30th depending on the month.
        if (out.month == 12 && out.day == length) out.festival = L("除夕", "New Year's Eve");
    }
    if (out.festival[0] == '\0') out.festival = festivalOn(kGregorianFestivals, month, day);

    out.cellLabel = out.festival[0] != '\0'    ? out.festival
                    : out.solarTerm[0] != '\0' ? out.solarTerm
                    : out.day == 1             ? out.monthName
                                               : out.dayName;
    return out;
}

}  // namespace core::lunar
