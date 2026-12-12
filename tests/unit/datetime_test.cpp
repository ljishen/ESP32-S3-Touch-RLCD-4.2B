#include <string>

#include "core/datetime.h"
#include "core/l10n.h"
#include "test.h"

using core::DateTime;

namespace {

int64_t utcOf(int year, int month, int day, int hour = 0, int minute = 0, int second = 0) {
    return core::fromCivil({year, month, day, hour, minute, second, 0});
}

int offsetAt(const char* zone, int64_t utc) {
    return core::utcOffsetSeconds(core::zoneById(zone), utc);
}

}  // namespace

TEST(datetime_civil_conversion) {
    DateTime t = core::toCivil(0);
    CHECK_EQ(core::isoDateTime(t), std::string("1970-01-01T00:00:00"));
    CHECK_EQ(t.weekday, 4);
    t = core::toCivil(1700000000);
    CHECK_EQ(core::isoDateTime(t), std::string("2023-11-14T22:13:20"));
    CHECK_EQ(t.weekday, 2);
    t = core::toCivil(1700000000, 8 * 3600);
    CHECK_EQ(core::isoDateTime(t), std::string("2023-11-15T06:13:20"));
    CHECK_EQ(t.weekday, 3);
    CHECK_EQ(core::isoDateTime(core::toCivil(-1)), std::string("1969-12-31T23:59:59"));
    CHECK_EQ(core::toCivil(-1).weekday, 3);
    CHECK_EQ(utcOf(2026, 12, 8), int64_t{1796688000});
    CHECK_EQ(core::fromCivil({2026, 12, 8, 8, 0, 0, 0}, 8 * 3600), int64_t{1796688000});

    // Every day of four centuries round-trips, and weekdays advance one by one.
    int64_t day = core::daysFromCivil(1900, 1, 1);
    int weekday = core::weekdayOf(1900, 1, 1);
    CHECK_EQ(weekday, 1);
    for (int year = 1900; year < 2300; ++year) {
        for (int month = 1; month <= 12; ++month) {
            for (int d = 1; d <= core::daysInMonth(year, month); ++d, ++day, weekday = (weekday + 1) % 7) {
                const DateTime back = core::toCivil(day * 86400 + 43200);
                if (back.year != year || back.month != month || back.day != d || back.weekday != weekday ||
                    core::daysFromCivil(year, month, d) != day) {
                    test::fail(__FILE__, __LINE__, "round trip " + core::isoDate({year, month, d}));
                    return;
                }
            }
        }
    }
}

TEST(datetime_calendar_basics) {
    CHECK(core::isLeapYear(2024));
    CHECK(!core::isLeapYear(2100));
    CHECK(core::isLeapYear(2000));
    CHECK_EQ(core::daysInMonth(2024, 2), 29);
    CHECK_EQ(core::daysInMonth(2026, 2), 28);
    CHECK_EQ(core::daysInMonth(2026, 12), 31);
    CHECK_EQ(core::weekdayOf(2026, 12, 8), 2);
    // Out-of-range fields carry.
    CHECK_EQ(core::fromCivil({2026, 13, 1, 0, 0, 0, 0}), utcOf(2027, 1, 1));
    CHECK_EQ(core::fromCivil({2026, 3, 0, 24, 0, 0, 0}), utcOf(2026, 3, 1));
    CHECK_EQ(core::fromCivil({2026, 0, 31, 0, 0, 0, 0}), utcOf(2025, 12, 31));
}

TEST(datetime_parses_iso) {
    DateTime t;
    CHECK(core::parseIso("2026-12-08", t));
    CHECK_EQ(core::isoDateTime(t), std::string("2026-12-08T00:00:00"));
    CHECK_EQ(t.weekday, 2);
    CHECK(core::parseIso("2026-12-08T09:05", t));
    CHECK_EQ(core::isoDateTime(t), std::string("2026-12-08T09:05:00"));
    CHECK(core::parseIso("2026-12-08T09:05:07.123+08:00", t));
    CHECK_EQ(t.second, 7);
    for (const char* bad : {"", "2026", "2026-13-01", "2026-02-29", "2026/12/08", "2026-12-08T25:00",
                            "2026-12-08T09", "2026-12-08X09:05", "2026-1-08"}) {
        if (core::parseIso(bad, t)) test::fail(__FILE__, __LINE__, std::string("accepted: ") + bad);
    }
}

TEST(datetime_zone_table) {
    CHECK(core::zones().size() >= 40);
    CHECK_EQ(std::string(core::zoneById("Asia/Tokyo").id), std::string("Asia/Tokyo"));
    CHECK_EQ(std::string(core::zoneById("Nowhere/Else").id), std::string("Asia/Shanghai"));
    const int64_t winter = utcOf(2026, 1, 15, 12);
    const int64_t summer = utcOf(2026, 7, 15, 12);
    for (const core::Zone& zone : core::zones()) {
        for (int64_t when : {winter, summer}) {
            const int offset = core::utcOffsetSeconds(zone, when);
            if (offset % 900 != 0 || offset < -12 * 3600 || offset > 14 * 3600) {
                test::fail(__FILE__, __LINE__, std::string("offset of ") + zone.id);
            }
        }
        // A rule that failed to parse would read as UTC.
        const bool utcNamed = std::string(zone.posix) == "GMT0" || std::string(zone.posix).rfind("GMT0", 0) == 0 ||
                              std::string(zone.posix).rfind("WET0", 0) == 0;
        if (!utcNamed && core::utcOffsetSeconds(zone, winter) == 0 && core::utcOffsetSeconds(zone, summer) == 0) {
            test::fail(__FILE__, __LINE__, std::string("rule of ") + zone.id);
        }
    }
    struct Expect {
        const char* id;
        int winterMinutes;
        int summerMinutes;
    };
    for (const Expect& e : {Expect{"Asia/Shanghai", 480, 480},      {"Pacific/Honolulu", -600, -600},
                            {"America/Los_Angeles", -480, -420},    {"America/New_York", -300, -240},
                            {"America/Phoenix", -420, -420},        {"America/Sao_Paulo", -180, -180},
                            {"Europe/London", 0, 60},               {"Europe/Paris", 60, 120},
                            {"Europe/Athens", 120, 180},            {"Africa/Cairo", 120, 180},
                            {"Europe/Moscow", 180, 180},            {"Asia/Tehran", 210, 210},
                            {"Asia/Kolkata", 330, 330},             {"Asia/Tokyo", 540, 540},
                            {"Australia/Adelaide", 630, 570},       {"Australia/Sydney", 660, 600},
                            {"Pacific/Auckland", 780, 720}}) {
        CHECK_EQ(offsetAt(e.id, winter) / 60, e.winterMinutes);
        CHECK_EQ(offsetAt(e.id, summer) / 60, e.summerMinutes);
    }
}

TEST(datetime_dst_transitions_to_the_second) {
    // New York 2026: forward on March 8 at 02:00 EST, back on November 1 at 02:00 EDT.
    CHECK_EQ(offsetAt("America/New_York", utcOf(2026, 3, 8, 6, 59, 59)), -5 * 3600);
    CHECK_EQ(offsetAt("America/New_York", utcOf(2026, 3, 8, 7)), -4 * 3600);
    CHECK_EQ(offsetAt("America/New_York", utcOf(2026, 11, 1, 5, 59, 59)), -4 * 3600);
    CHECK_EQ(offsetAt("America/New_York", utcOf(2026, 11, 1, 6)), -5 * 3600);
    // Paris 2026: last Sundays of March and October, at 01:00 UTC.
    CHECK_EQ(offsetAt("Europe/Paris", utcOf(2026, 3, 29, 0, 59, 59)), 3600);
    CHECK_EQ(offsetAt("Europe/Paris", utcOf(2026, 3, 29, 1)), 7200);
    CHECK_EQ(offsetAt("Europe/Paris", utcOf(2026, 10, 25, 0, 59, 59)), 7200);
    CHECK_EQ(offsetAt("Europe/Paris", utcOf(2026, 10, 25, 1)), 3600);
    // Sydney: daylight time spans the new year; ends April 5 2026 at 03:00 AEDT,
    // starts October 4 2026 at 02:00 AEST.
    CHECK_EQ(offsetAt("Australia/Sydney", utcOf(2025, 12, 31, 23, 59, 59)), 11 * 3600);
    CHECK_EQ(offsetAt("Australia/Sydney", utcOf(2026, 1, 1)), 11 * 3600);
    CHECK_EQ(offsetAt("Australia/Sydney", utcOf(2026, 4, 4, 15, 59, 59)), 11 * 3600);
    CHECK_EQ(offsetAt("Australia/Sydney", utcOf(2026, 4, 4, 16)), 10 * 3600);
    CHECK_EQ(offsetAt("Australia/Sydney", utcOf(2026, 10, 3, 15, 59, 59)), 10 * 3600);
    CHECK_EQ(offsetAt("Australia/Sydney", utcOf(2026, 10, 3, 16)), 11 * 3600);
    // Cairo 2026: from the last Friday of April 00:00 to the last Thursday of October 24:00.
    CHECK_EQ(offsetAt("Africa/Cairo", utcOf(2026, 4, 23, 21, 59, 59)), 2 * 3600);
    CHECK_EQ(offsetAt("Africa/Cairo", utcOf(2026, 4, 23, 22)), 3 * 3600);
    CHECK_EQ(offsetAt("Africa/Cairo", utcOf(2026, 10, 29, 20, 59, 59)), 3 * 3600);
    CHECK_EQ(offsetAt("Africa/Cairo", utcOf(2026, 10, 29, 21)), 2 * 3600);
}

TEST(datetime_text_in_both_languages) {
    const DateTime t = core::toCivil(utcOf(2026, 12, 8, 21, 5, 9));
    const DateTime morning = core::toCivil(utcOf(2026, 12, 8, 0, 7));

    core::setLanguage(core::Language::Chinese);
    CHECK_EQ(core::formatTime(t, true), std::string("21:05"));
    CHECK_EQ(core::formatTime(t, false), std::string("9:05"));
    CHECK_EQ(core::formatTime(morning, false), std::string("12:07"));
    CHECK_EQ(core::formatTime(morning, true), std::string("00:07"));
    CHECK_EQ(std::string(core::periodName(t)), std::string("下午"));
    CHECK_EQ(std::string(core::periodName(morning)), std::string("上午"));
    CHECK_EQ(core::formatDate(t), std::string("12月8日 星期二"));
    CHECK_EQ(core::formatLongDate(t), std::string("2026年12月8日"));
    CHECK_EQ(core::formatMonthYear(2026, 12), std::string("2026年12月"));
    CHECK_EQ(std::string(core::weekdayShortName(0)), std::string("周日"));
    CHECK_EQ(std::string(core::monthName(3)), std::string("3月"));
    CHECK_EQ(std::string(core::cityName(core::zoneById("Europe/London"))), std::string("伦敦"));

    core::setLanguage(core::Language::English);
    CHECK_EQ(std::string(core::periodName(t)), std::string("PM"));
    CHECK_EQ(core::formatDate(t), std::string("Tue, Dec 8"));
    CHECK_EQ(core::formatLongDate(t), std::string("December 8, 2026"));
    CHECK_EQ(core::formatMonthYear(2026, 12), std::string("December 2026"));
    CHECK_EQ(std::string(core::weekdayName(2)), std::string("Tuesday"));
    CHECK_EQ(std::string(core::cityName(core::zoneById("Europe/London"))), std::string("London"));
    CHECK_EQ(core::formatTimeOfDay(19 * 60 + 5, false), std::string("7:05 PM"));
    CHECK_EQ(core::formatTimeOfDay(19 * 60 + 5, true), std::string("19:05"));
    core::setLanguage(core::Language::Chinese);
}

// Minutes after midnight, as alarms and Do Not Disturb keep a time of day.
TEST(datetime_time_of_day_from_minutes) {
    core::setLanguage(core::Language::Chinese);
    CHECK_EQ(core::formatTimeOfDay(7 * 60 + 5, true), std::string("07:05"));
    CHECK_EQ(core::formatTimeOfDay(0, true), std::string("00:00"));
    CHECK_EQ(core::formatTimeOfDay(7 * 60 + 5, false), std::string("上午7:05"));
    CHECK_EQ(core::formatTimeOfDay(30, false), std::string("上午12:30"));
    CHECK_EQ(core::formatTimeOfDay(12 * 60, false), std::string("下午12:00"));
    CHECK_EQ(core::formatTimeOfDay(23 * 60 + 59, false), std::string("下午11:59"));
    CHECK_EQ(core::formatTimeOfDay(1440 + 61, true), std::string("01:01"));  // past midnight: the next day's
    CHECK_EQ(core::formatTimeOfDay(-60, true), std::string("23:00"));
}

TEST(datetime_durations_and_offsets) {
    CHECK_EQ(core::formatDuration(3909), std::string("1:05:09"));
    CHECK_EQ(core::formatDuration(309), std::string("5:09"));
    CHECK_EQ(core::formatDuration(9), std::string("0:09"));
    CHECK_EQ(core::formatDuration(0), std::string("0:00"));
    CHECK_EQ(core::formatDuration(-5), std::string("0:00"));
    CHECK_EQ(core::formatDuration(100 * 3600), std::string("100:00:00"));
    CHECK_EQ(core::offsetLabel(8 * 3600), std::string("UTC+8"));
    CHECK_EQ(core::offsetLabel(-(3 * 3600 + 1800)), std::string("UTC-3:30"));
    CHECK_EQ(core::offsetLabel(0), std::string("UTC+0"));
}
