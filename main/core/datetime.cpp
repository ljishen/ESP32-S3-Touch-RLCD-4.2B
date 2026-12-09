#include "core/datetime.h"

#include <cstdio>
#include <cstdlib>

#include "core/l10n.h"

namespace core {

namespace {

constexpr int64_t kSecondsPerDay = 86400;

int64_t floorDiv(int64_t a, int64_t b) {
    return a / b - ((a % b != 0 && (a % b < 0) != (b < 0)) ? 1 : 0);
}

// One "Mm.w.d[/time]" transition of a POSIX rule.
struct Transition {
    int month = 0;
    int week = 0;     // 1..5, 5 = last
    int weekday = 0;  // 0 = Sunday
    int timeSeconds = 2 * 3600;
};

struct Rule {
    int standardOffset = 0;  // seconds east of UTC
    int daylightOffset = 0;
    bool hasDaylight = false;
    Transition start;
    Transition end;
};

// Cursor over a POSIX TZ string. The table below is the only input, so a rule
// that does not parse is a bug caught by the unit tests, not a runtime condition.
class RuleParser {
public:
    explicit RuleParser(const char* text) : p_(text) {}

    bool parse(Rule& rule) {
        if (!name()) return false;
        int west = 0;
        if (!hms(west)) return false;
        rule.standardOffset = -west;
        if (*p_ == '\0') return true;

        if (!name()) return false;
        rule.hasDaylight = true;
        rule.daylightOffset = rule.standardOffset + 3600;
        if (*p_ != ',') {
            if (!hms(west)) return false;
            rule.daylightOffset = -west;
        }
        return take(',') && transition(rule.start) && take(',') && transition(rule.end) &&
               *p_ == '\0';
    }

private:
    bool take(char c) {
        if (*p_ != c) return false;
        ++p_;
        return true;
    }

    bool number(int& out) {
        if (*p_ < '0' || *p_ > '9') return false;
        out = 0;
        while (*p_ >= '0' && *p_ <= '9') out = out * 10 + (*p_++ - '0');
        return true;
    }

    bool name() {
        if (take('<')) {
            while (*p_ != '\0' && *p_ != '>') ++p_;
            return take('>');
        }
        const char* start = p_;
        while ((*p_ >= 'A' && *p_ <= 'Z') || (*p_ >= 'a' && *p_ <= 'z')) ++p_;
        return p_ - start >= 3;
    }

    // [+-]hh[:mm[:ss]] as seconds.
    bool hms(int& out) {
        int sign = 1;
        if (take('-')) sign = -1;
        else take('+');
        int hours = 0, minutes = 0, seconds = 0;
        if (!number(hours)) return false;
        if (take(':')) {
            if (!number(minutes)) return false;
            if (take(':') && !number(seconds)) return false;
        }
        out = sign * (hours * 3600 + minutes * 60 + seconds);
        return true;
    }

    bool transition(Transition& out) {
        if (!take('M') || !number(out.month) || !take('.') || !number(out.week) || !take('.') ||
            !number(out.weekday)) {
            return false;
        }
        if (take('/')) return hms(out.timeSeconds);
        return true;
    }

    const char* p_;
};

// Seconds since the epoch of the transition in `year`, as local wall time.
int64_t transitionLocal(const Transition& t, int year) {
    int day = 1 + (t.weekday - weekdayOf(year, t.month, 1) + 7) % 7 + (t.week - 1) * 7;
    if (day > daysInMonth(year, t.month)) day -= 7;  // week 5 means "last"
    return daysFromCivil(year, t.month, day) * kSecondsPerDay + t.timeSeconds;
}

// Sorted west to east by standard offset, the order a picker shows them in.
constexpr Zone kZones[] = {
    {"Pacific/Honolulu", "檀香山", "Honolulu", "HST10"},
    {"America/Anchorage", "安克雷奇", "Anchorage", "AKST9AKDT,M3.2.0,M11.1.0"},
    {"America/Los_Angeles", "洛杉矶", "Los Angeles", "PST8PDT,M3.2.0,M11.1.0"},
    {"America/Vancouver", "温哥华", "Vancouver", "PST8PDT,M3.2.0,M11.1.0"},
    {"America/Denver", "丹佛", "Denver", "MST7MDT,M3.2.0,M11.1.0"},
    {"America/Phoenix", "凤凰城", "Phoenix", "MST7"},
    {"America/Chicago", "芝加哥", "Chicago", "CST6CDT,M3.2.0,M11.1.0"},
    {"America/Mexico_City", "墨西哥城", "Mexico City", "CST6"},
    {"America/New_York", "纽约", "New York", "EST5EDT,M3.2.0,M11.1.0"},
    {"America/Toronto", "多伦多", "Toronto", "EST5EDT,M3.2.0,M11.1.0"},
    {"America/Bogota", "波哥大", "Bogota", "<-05>5"},
    {"America/Sao_Paulo", "圣保罗", "Sao Paulo", "<-03>3"},
    {"America/Argentina/Buenos_Aires", "布宜诺斯艾利斯", "Buenos Aires", "<-03>3"},
    {"Atlantic/Reykjavik", "雷克雅未克", "Reykjavik", "GMT0"},
    {"Europe/London", "伦敦", "London", "GMT0BST,M3.5.0/1,M10.5.0"},
    {"Europe/Lisbon", "里斯本", "Lisbon", "WET0WEST,M3.5.0/1,M10.5.0"},
    {"Africa/Lagos", "拉各斯", "Lagos", "WAT-1"},
    {"Europe/Paris", "巴黎", "Paris", "CET-1CEST,M3.5.0,M10.5.0/3"},
    {"Europe/Berlin", "柏林", "Berlin", "CET-1CEST,M3.5.0,M10.5.0/3"},
    {"Europe/Madrid", "马德里", "Madrid", "CET-1CEST,M3.5.0,M10.5.0/3"},
    {"Europe/Rome", "罗马", "Rome", "CET-1CEST,M3.5.0,M10.5.0/3"},
    {"Europe/Amsterdam", "阿姆斯特丹", "Amsterdam", "CET-1CEST,M3.5.0,M10.5.0/3"},
    {"Europe/Stockholm", "斯德哥尔摩", "Stockholm", "CET-1CEST,M3.5.0,M10.5.0/3"},
    {"Europe/Zurich", "苏黎世", "Zurich", "CET-1CEST,M3.5.0,M10.5.0/3"},
    {"Europe/Athens", "雅典", "Athens", "EET-2EEST,M3.5.0/3,M10.5.0/4"},
    {"Europe/Helsinki", "赫尔辛基", "Helsinki", "EET-2EEST,M3.5.0/3,M10.5.0/4"},
    {"Europe/Kyiv", "基辅", "Kyiv", "EET-2EEST,M3.5.0/3,M10.5.0/4"},
    {"Africa/Cairo", "开罗", "Cairo", "EET-2EEST,M4.5.5/0,M10.5.4/24"},
    {"Africa/Johannesburg", "约翰内斯堡", "Johannesburg", "SAST-2"},
    {"Europe/Istanbul", "伊斯坦布尔", "Istanbul", "<+03>-3"},
    {"Europe/Moscow", "莫斯科", "Moscow", "MSK-3"},
    {"Africa/Nairobi", "内罗毕", "Nairobi", "EAT-3"},
    {"Asia/Tehran", "德黑兰", "Tehran", "<+0330>-3:30"},
    {"Asia/Dubai", "迪拜", "Dubai", "<+04>-4"},
    {"Asia/Karachi", "卡拉奇", "Karachi", "PKT-5"},
    {"Asia/Kolkata", "新德里", "New Delhi", "IST-5:30"},
    {"Asia/Dhaka", "达卡", "Dhaka", "<+06>-6"},
    {"Asia/Urumqi", "乌鲁木齐", "Urumqi", "<+06>-6"},
    {"Asia/Bangkok", "曼谷", "Bangkok", "<+07>-7"},
    {"Asia/Jakarta", "雅加达", "Jakarta", "WIB-7"},
    {"Asia/Shanghai", "北京", "Beijing", "CST-8"},
    {"Asia/Hong_Kong", "香港", "Hong Kong", "HKT-8"},
    {"Asia/Taipei", "台北", "Taipei", "CST-8"},
    {"Asia/Singapore", "新加坡", "Singapore", "<+08>-8"},
    {"Australia/Perth", "珀斯", "Perth", "AWST-8"},
    {"Asia/Tokyo", "东京", "Tokyo", "JST-9"},
    {"Asia/Seoul", "首尔", "Seoul", "KST-9"},
    {"Australia/Adelaide", "阿德莱德", "Adelaide", "ACST-9:30ACDT,M10.1.0,M4.1.0/3"},
    {"Australia/Brisbane", "布里斯班", "Brisbane", "AEST-10"},
    {"Australia/Sydney", "悉尼", "Sydney", "AEST-10AEDT,M10.1.0,M4.1.0/3"},
    {"Pacific/Auckland", "奥克兰", "Auckland", "NZST-12NZDT,M9.5.0,M4.1.0/3"},
};

constexpr std::string_view kDefaultZone = "Asia/Shanghai";

constexpr const char* kMonthsEn[] = {"January", "February", "March",     "April",   "May",      "June",
                                     "July",    "August",   "September", "October", "November", "December"};
constexpr const char* kWeekdaysZh[] = {"星期日", "星期一", "星期二", "星期三", "星期四", "星期五", "星期六"};
constexpr const char* kWeekdaysShortZh[] = {"周日", "周一", "周二", "周三", "周四", "周五", "周六"};
constexpr const char* kWeekdaysEn[] = {"Sunday",   "Monday", "Tuesday", "Wednesday",
                                       "Thursday", "Friday", "Saturday"};
constexpr const char* kWeekdaysShortEn[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
constexpr const char* kMonthsZh[] = {"1月", "2月", "3月", "4月",  "5月",  "6月",
                                     "7月", "8月", "9月", "10月", "11月", "12月"};

template <typename... Args>
std::string format(const char* pattern, Args... args) {
    char text[48];
    std::snprintf(text, sizeof(text), pattern, args...);
    return text;
}

bool chinese() {
    return language() == Language::Chinese;
}

int wrapIndex(int value, int count) {
    return ((value % count) + count) % count;
}

}  // namespace

bool isLeapYear(int year) {
    return (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
}

int daysInMonth(int year, int month) {
    constexpr int kDays[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    const int index = wrapIndex(month - 1, 12);
    return index == 1 && isLeapYear(year) ? 29 : kDays[index];
}

// Howard Hinnant's days_from_civil: exact for every date, no table, no loop.
int64_t daysFromCivil(int year, int month, int day) {
    const int64_t y = month <= 2 ? year - 1 : year;
    const int64_t era = floorDiv(y, 400);
    const int64_t yearOfEra = y - era * 400;
    const int64_t dayOfYear = (153 * (month > 2 ? month - 3 : month + 9) + 2) / 5 + day - 1;
    const int64_t dayOfEra = yearOfEra * 365 + yearOfEra / 4 - yearOfEra / 100 + dayOfYear;
    return era * 146097 + dayOfEra - 719468;
}

int weekdayOf(int year, int month, int day) {
    return wrapIndex(static_cast<int>((daysFromCivil(year, month, day) + 4) % 7), 7);  // 1970-01-01 was a Thursday
}

DateTime toCivil(int64_t utc, int offsetSeconds) {
    const int64_t local = utc + offsetSeconds;
    const int64_t days = floorDiv(local, kSecondsPerDay);
    const int secondOfDay = static_cast<int>(local - days * kSecondsPerDay);

    // Inverse of daysFromCivil.
    const int64_t z = days + 719468;
    const int64_t era = floorDiv(z, 146097);
    const int64_t dayOfEra = z - era * 146097;
    const int64_t yearOfEra =
        (dayOfEra - dayOfEra / 1460 + dayOfEra / 36524 - dayOfEra / 146096) / 365;
    const int64_t dayOfYear = dayOfEra - (365 * yearOfEra + yearOfEra / 4 - yearOfEra / 100);
    const int64_t shiftedMonth = (5 * dayOfYear + 2) / 153;

    DateTime out;
    out.day = static_cast<int>(dayOfYear - (153 * shiftedMonth + 2) / 5 + 1);
    out.month = static_cast<int>(shiftedMonth < 10 ? shiftedMonth + 3 : shiftedMonth - 9);
    out.year = static_cast<int>(yearOfEra + era * 400 + (out.month <= 2 ? 1 : 0));
    out.hour = secondOfDay / 3600;
    out.minute = secondOfDay / 60 % 60;
    out.second = secondOfDay % 60;
    out.weekday = static_cast<int>(days + 4 - floorDiv(days + 4, 7) * 7);
    return out;
}

int64_t fromCivil(const DateTime& time, int offsetSeconds) {
    // Normalise the month first; days and smaller units carry by plain addition.
    const int64_t months = static_cast<int64_t>(time.year) * 12 + (time.month - 1);
    const int year = static_cast<int>(floorDiv(months, 12));
    const int month = static_cast<int>(months - static_cast<int64_t>(year) * 12) + 1;
    return (daysFromCivil(year, month, 1) + time.day - 1) * kSecondsPerDay +
           time.hour * 3600LL + time.minute * 60LL + time.second - offsetSeconds;
}

std::string isoDate(const DateTime& time) {
    return format("%04d-%02d-%02d", time.year, time.month, time.day);
}

std::string isoDateTime(const DateTime& time) {
    return format("%04d-%02d-%02dT%02d:%02d:%02d", time.year, time.month, time.day, time.hour,
                  time.minute, time.second);
}

bool parseIso(std::string_view text, DateTime& out) {
    // Fixed columns: YYYY-MM-DDTHH:MM:SS
    const auto digits = [&](size_t at, size_t count, int& value) {
        if (text.size() < at + count) return false;
        value = 0;
        for (size_t i = at; i < at + count; ++i) {
            if (text[i] < '0' || text[i] > '9') return false;
            value = value * 10 + (text[i] - '0');
        }
        return true;
    };
    DateTime t;
    if (!digits(0, 4, t.year) || text.size() < 10 || text[4] != '-' || !digits(5, 2, t.month) ||
        text[7] != '-' || !digits(8, 2, t.day)) {
        return false;
    }
    if (t.month < 1 || t.month > 12 || t.day < 1 || t.day > daysInMonth(t.year, t.month)) return false;
    if (text.size() > 10) {
        if ((text[10] != 'T' && text[10] != ' ') || !digits(11, 2, t.hour) || text.size() < 16 ||
            text[13] != ':' || !digits(14, 2, t.minute)) {
            return false;
        }
        if (text.size() > 16 && text[16] == ':' && !digits(17, 2, t.second)) return false;
        if (t.hour > 23 || t.minute > 59 || t.second > 60) return false;
    }
    t.weekday = weekdayOf(t.year, t.month, t.day);
    out = t;
    return true;
}

std::span<const Zone> zones() {
    return kZones;
}

const Zone& zoneById(std::string_view id) {
    const Zone* fallback = &kZones[0];
    for (const Zone& zone : kZones) {
        if (id == zone.id) return zone;
        if (kDefaultZone == zone.id) fallback = &zone;
    }
    return *fallback;
}

const char* cityName(const Zone& zone) {
    return L(zone.cityZh, zone.cityEn);
}

int utcOffsetSeconds(const Zone& zone, int64_t utc) {
    Rule rule;
    if (!RuleParser(zone.posix).parse(rule) || !rule.hasDaylight) return rule.standardOffset;

    // Both transitions are given in the wall time in force just before them.
    const int year = toCivil(utc, rule.standardOffset).year;
    const int64_t start = transitionLocal(rule.start, year) - rule.standardOffset;
    const int64_t end = transitionLocal(rule.end, year) - rule.daylightOffset;
    // South of the equator daylight time spans the new year: the year starts in it.
    const bool daylight = start < end ? (utc >= start && utc < end) : (utc >= start || utc < end);
    return daylight ? rule.daylightOffset : rule.standardOffset;
}

std::string offsetLabel(int offsetSeconds) {
    const int minutes = std::abs(offsetSeconds) / 60;
    const char sign = offsetSeconds < 0 ? '-' : '+';
    if (minutes % 60 == 0) return format("UTC%c%d", sign, minutes / 60);
    return format("UTC%c%d:%02d", sign, minutes / 60, minutes % 60);
}

std::string formatTime(const DateTime& time, bool use24h) {
    if (use24h) return format("%02d:%02d", time.hour, time.minute);
    const int hour = time.hour % 12 == 0 ? 12 : time.hour % 12;
    return format("%d:%02d", hour, time.minute);
}

const char* periodName(const DateTime& time) {
    return time.hour < 12 ? L("上午", "AM") : L("下午", "PM");
}

const char* weekdayName(int weekday) {
    const int index = wrapIndex(weekday, 7);
    return chinese() ? kWeekdaysZh[index] : kWeekdaysEn[index];
}

const char* weekdayShortName(int weekday) {
    const int index = wrapIndex(weekday, 7);
    return chinese() ? kWeekdaysShortZh[index] : kWeekdaysShortEn[index];
}

const char* monthName(int month) {
    const int index = wrapIndex(month - 1, 12);
    return chinese() ? kMonthsZh[index] : kMonthsEn[index];
}

std::string formatDate(const DateTime& time) {
    if (chinese()) return format("%d月%d日 %s", time.month, time.day, weekdayName(time.weekday));
    return format("%s, %.3s %d", weekdayShortName(time.weekday), monthName(time.month), time.day);
}

std::string formatLongDate(const DateTime& time) {
    if (chinese()) return format("%d年%d月%d日", time.year, time.month, time.day);
    return format("%s %d, %d", monthName(time.month), time.day, time.year);
}

std::string formatMonthYear(int year, int month) {
    if (chinese()) return format("%d年%d月", year, month);
    return format("%s %d", monthName(month), year);
}

std::string formatDuration(int64_t seconds) {
    if (seconds < 0) seconds = 0;
    const long long hours = seconds / 3600;
    const int minutes = static_cast<int>(seconds / 60 % 60);
    const int rest = static_cast<int>(seconds % 60);
    if (hours > 0) return format("%lld:%02d:%02d", hours, minutes, rest);
    return format("%d:%02d", minutes, rest);
}

std::string relativeDayName(const DateTime& day, const DateTime& today) {
    const int64_t delta = daysFromCivil(day.year, day.month, day.day) -
                          daysFromCivil(today.year, today.month, today.day);
    if (delta == 0) return L("今天", "Today");
    if (delta == 1) return L("明天", "Tomorrow");
    if (delta == -1) return L("昨天", "Yesterday");
    DateTime dated = day;
    dated.weekday = weekdayOf(day.year, day.month, day.day);
    if (delta > 1 && delta < 7) return weekdayName(dated.weekday);
    return formatDate(dated);
}

}  // namespace core
