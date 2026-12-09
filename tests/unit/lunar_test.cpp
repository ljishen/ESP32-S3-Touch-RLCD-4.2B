#include <string>

#include "core/datetime.h"
#include "core/l10n.h"
#include "core/lunar.h"
#include "test.h"

namespace lunar = core::lunar;

namespace {

std::string label(int year, int month, int day) {
    return lunar::fromGregorian(year, month, day).cellLabel;
}

std::string festival(int year, int month, int day) {
    return lunar::fromGregorian(year, month, day).festival;
}

}  // namespace

TEST(lunar_new_year_days) {
    struct NewYear {
        int year, month, day;
        const char* name;
        const char* zodiac;
    };
    for (const NewYear& n : {NewYear{1901, 2, 19, "辛丑", "牛"}, {1984, 2, 2, "甲子", "鼠"},
                             {2000, 2, 5, "庚辰", "龙"},         {2024, 2, 10, "甲辰", "龙"},
                             {2025, 1, 29, "乙巳", "蛇"},        {2026, 2, 17, "丙午", "马"},
                             {2027, 2, 6, "丁未", "羊"},         {2030, 2, 3, "庚戌", "狗"},
                             {2099, 1, 21, "己未", "羊"}}) {
        const lunar::Date d = lunar::fromGregorian(n.year, n.month, n.day);
        CHECK(d.valid);
        CHECK_EQ(d.year, n.year);
        CHECK_EQ(d.month, 1);
        CHECK_EQ(d.day, 1);
        CHECK(!d.leap);
        CHECK_EQ(d.yearName, std::string(n.name));
        CHECK_EQ(std::string(d.zodiac), std::string(n.zodiac));
        CHECK_EQ(std::string(d.monthName), std::string("正月"));
        CHECK_EQ(std::string(d.dayName), std::string("初一"));
        CHECK_EQ(std::string(d.festival), std::string("春节"));
    }
    // The day before still belongs to the old lunar year.
    const lunar::Date eve = lunar::fromGregorian(2024, 2, 9);
    CHECK_EQ(eve.year, 2023);
    CHECK_EQ(eve.yearName, std::string("癸卯"));
    CHECK_EQ(eve.month, 12);
    CHECK_EQ(eve.day, 30);
}

TEST(lunar_leap_months) {
    lunar::Date d = lunar::fromGregorian(2023, 3, 22);
    CHECK(d.leap);
    CHECK_EQ(d.month, 2);
    CHECK_EQ(d.day, 1);
    CHECK_EQ(std::string(d.monthName), std::string("闰二月"));
    CHECK_EQ(std::string(d.cellLabel), std::string("闰二月"));
    CHECK(!lunar::fromGregorian(2023, 3, 21).leap);
    CHECK(lunar::fromGregorian(2023, 4, 19).leap);
    d = lunar::fromGregorian(2023, 4, 20);
    CHECK(!d.leap);
    CHECK_EQ(d.month, 3);
    CHECK_EQ(d.day, 1);

    d = lunar::fromGregorian(2025, 7, 25);
    CHECK(d.leap);
    CHECK_EQ(d.month, 6);
    CHECK_EQ(d.day, 1);
    d = lunar::fromGregorian(2025, 8, 23);
    CHECK(!d.leap);
    CHECK_EQ(d.month, 7);
    CHECK_EQ(d.day, 1);
    // Festivals are not repeated in a leap month: 2025-08-29 is 七夕, a month after 闰六月初七.
    CHECK_EQ(festival(2025, 8, 29), std::string("七夕"));
}

TEST(lunar_range_is_bounded) {
    CHECK(lunar::fromGregorian(1901, 1, 1).valid);
    CHECK_EQ(lunar::fromGregorian(1901, 1, 1).year, 1900);
    CHECK_EQ(lunar::fromGregorian(1901, 1, 1).month, 11);
    CHECK_EQ(lunar::fromGregorian(1901, 1, 1).day, 11);
    CHECK(lunar::fromGregorian(2099, 12, 31).valid);
    CHECK(!lunar::fromGregorian(1900, 12, 31).valid);
    CHECK(!lunar::fromGregorian(2100, 1, 1).valid);
    CHECK(!lunar::fromGregorian(2026, 2, 30).valid);
    CHECK(!lunar::fromGregorian(2026, 13, 1).valid);
    CHECK_EQ(std::string(lunar::fromGregorian(2100, 1, 1).cellLabel), std::string());
    CHECK_EQ(lunar::solarTermDay(2100, 0), 0);
    CHECK_EQ(lunar::solarTermDay(2026, 24), 0);
}

// Days of the 24 solar terms, 小寒 first, as published by the Hong Kong Observatory.
TEST(lunar_solar_terms_2024_to_2030) {
    constexpr int kDays[7][lunar::kSolarTermCount] = {
        {6, 20, 4, 19, 5, 20, 4, 19, 5, 20, 5, 21, 6, 22, 7, 22, 7, 22, 8, 23, 7, 22, 6, 21},  // 2024
        {5, 20, 3, 18, 5, 20, 4, 20, 5, 21, 5, 21, 7, 22, 7, 23, 7, 23, 8, 23, 7, 22, 7, 21},  // 2025
        {5, 20, 4, 18, 5, 20, 5, 20, 5, 21, 5, 21, 7, 23, 7, 23, 7, 23, 8, 23, 7, 22, 7, 22},  // 2026
        {5, 20, 4, 19, 6, 21, 5, 20, 6, 21, 6, 21, 7, 23, 8, 23, 8, 23, 8, 23, 7, 22, 7, 22},  // 2027
        {6, 20, 4, 19, 5, 20, 4, 19, 5, 20, 5, 21, 6, 22, 7, 22, 7, 22, 8, 23, 7, 22, 6, 21},  // 2028
        {5, 20, 3, 18, 5, 20, 4, 20, 5, 21, 5, 21, 7, 22, 7, 23, 7, 23, 8, 23, 7, 22, 7, 21},  // 2029
        {5, 20, 4, 18, 5, 20, 5, 20, 5, 21, 5, 21, 7, 23, 7, 23, 7, 23, 8, 23, 7, 22, 7, 22},  // 2030
    };
    for (int year = 2024; year <= 2030; ++year) {
        for (int term = 0; term < lunar::kSolarTermCount; ++term) {
            CHECK_EQ(lunar::solarTermDay(year, term), kDays[year - 2024][term]);
        }
    }
    CHECK_EQ(std::string(lunar::fromGregorian(2026, 4, 5).solarTerm), std::string("清明"));
    CHECK_EQ(std::string(lunar::fromGregorian(2026, 4, 4).solarTerm), std::string());
    CHECK_EQ(std::string(lunar::fromGregorian(2026, 12, 22).solarTerm), std::string("冬至"));
    CHECK_EQ(std::string(lunar::fromGregorian(2026, 2, 18).solarTerm), std::string("雨水"));
    CHECK_EQ(std::string(lunar::solarTermName(0)), std::string("小寒"));
    CHECK_EQ(std::string(lunar::solarTermName(23)), std::string("冬至"));
    // Years where the plain formula is a day off.
    CHECK_EQ(lunar::solarTermDay(2021, 23), 21);
    CHECK_EQ(lunar::solarTermDay(2008, 9), 21);
    CHECK_EQ(lunar::solarTermDay(1982, 0), 6);
    CHECK_EQ(lunar::solarTermDay(2000, 2), 4);
}

TEST(lunar_festivals) {
    CHECK_EQ(festival(2026, 2, 17), std::string("春节"));
    CHECK_EQ(festival(2026, 3, 3), std::string("元宵"));
    CHECK_EQ(festival(2026, 6, 19), std::string("端午"));
    CHECK_EQ(festival(2026, 8, 19), std::string("七夕"));
    CHECK_EQ(festival(2026, 9, 25), std::string("中秋"));
    CHECK_EQ(festival(2026, 10, 18), std::string("重阳"));
    CHECK_EQ(festival(2026, 1, 26), std::string("腊八"));
    // 除夕 is the last day of the twelfth month, whether it has 29 or 30 days.
    CHECK_EQ(festival(2026, 2, 16), std::string("除夕"));
    CHECK_EQ(lunar::fromGregorian(2026, 2, 16).day, 29);
    CHECK_EQ(festival(2025, 1, 28), std::string("除夕"));
    CHECK_EQ(festival(2024, 2, 9), std::string("除夕"));
    CHECK_EQ(lunar::fromGregorian(2024, 2, 9).day, 30);
    CHECK_EQ(festival(2024, 2, 8), std::string());

    CHECK_EQ(festival(2026, 1, 1), std::string("元旦"));
    CHECK_EQ(festival(2026, 2, 14), std::string("情人节"));
    CHECK_EQ(festival(2026, 3, 8), std::string("妇女节"));
    CHECK_EQ(festival(2026, 5, 1), std::string("劳动节"));
    CHECK_EQ(festival(2026, 6, 1), std::string("儿童节"));
    CHECK_EQ(festival(2026, 9, 10), std::string("教师节"));
    CHECK_EQ(festival(2026, 10, 1), std::string("国庆"));
    CHECK_EQ(festival(2026, 12, 25), std::string("圣诞"));
    // A lunar festival wins over a Gregorian one on the same day (2010-02-14).
    CHECK_EQ(festival(2010, 2, 14), std::string("春节"));
}

TEST(lunar_cell_label_priority) {
    CHECK_EQ(label(2026, 2, 17), std::string("春节"));   // festival, also the first of a month
    CHECK_EQ(label(2026, 12, 22), std::string("冬至"));  // solar term
    CHECK_EQ(label(2026, 12, 9), std::string("冬月"));   // first day of a lunar month
    CHECK_EQ(label(2026, 12, 8), std::string("三十"));
    CHECK_EQ(label(2026, 12, 10), std::string("初二"));
    CHECK_EQ(label(2026, 12, 18), std::string("初十"));
    CHECK_EQ(label(2026, 12, 28), std::string("二十"));
    CHECK_EQ(label(2026, 12, 29), std::string("廿一"));
    // 2029-04-04 is both 清明 and a plain lunar day: the term shows.
    CHECK_EQ(label(2029, 4, 4), std::string("清明"));
    // 2028-10-01 is 国庆 and no solar term; 2025-10-06 is 中秋.
    CHECK_EQ(label(2028, 10, 1), std::string("国庆"));
    CHECK_EQ(label(2025, 10, 6), std::string("中秋"));
}

TEST(lunar_english_names) {
    core::setLanguage(core::Language::English);
    const lunar::Date d = lunar::fromGregorian(2024, 2, 10);
    CHECK_EQ(d.yearName, std::string("Jiachen"));
    CHECK_EQ(std::string(d.zodiac), std::string("Dragon"));
    CHECK_EQ(std::string(d.monthName), std::string("Month 1"));
    CHECK_EQ(std::string(d.dayName), std::string("1"));
    CHECK_EQ(std::string(d.festival), std::string("Spring Festival"));
    CHECK_EQ(std::string(lunar::fromGregorian(2023, 3, 22).monthName), std::string("Leap Month 2"));
    CHECK_EQ(std::string(lunar::fromGregorian(2026, 4, 5).solarTerm), std::string("Qingming"));
    CHECK_EQ(label(2026, 12, 25), std::string("Christmas"));
    CHECK_EQ(label(2026, 12, 10), std::string("2"));
    core::setLanguage(core::Language::Chinese);
}
