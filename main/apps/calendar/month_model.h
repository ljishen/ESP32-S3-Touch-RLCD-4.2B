// The Calendar's month grid as plain data: which month is shown, how its days fall
// on a Monday-first grid, and which day is selected. No drawing and no clock: the
// screen feeds it today's date.
#pragma once

#include <cstdint>

#include "core/lunar.h"

namespace app::calendar {

struct Day {
    int year = 1970;
    int month = 1;
    int day = 1;
    constexpr bool operator==(const Day&) const = default;
};

// The lunar tables bound what the calendar can show.
inline constexpr int kFirstYear = core::lunar::kFirstYear;
inline constexpr int kLastYear = core::lunar::kLastYear;

// Column (0 = Monday) of the first day of the month.
int firstColumn(int year, int month);
// Rows the month occupies: 4 (a 28-day February that starts on Monday) to 6.
int weeksNeeded(int year, int month);
// Days from `from` to `to`; negative when `to` is earlier.
int64_t daysBetween(Day from, Day to);

class MonthModel {
public:
    explicit MonthModel(Day today);

    int year() const { return year_; }
    int month() const { return month_; }
    Day today() const { return today_; }
    Day selected() const { return selected_; }
    // The user chose a day other than today, so the selection no longer follows today.
    bool userPicked() const { return picked_; }

    int weeks() const { return weeksNeeded(year_, month_); }
    // Day of the shown month in grid cell `cell` (row * 7 + column), 0 when the cell
    // belongs to a neighbouring month.
    int dayAt(int cell) const;
    // The date in any cell, including the neighbouring months' days that fill the
    // first and last rows.
    Day dateAt(int cell) const;

    // The month `delta` months away, if it is within kFirstYear..kLastYear.
    bool canStep(int delta) const;
    // Navigation moves the selection with it, so the detail strip always describes
    // a visible day: today in today's month, otherwise the first of the month.
    bool step(int delta);
    bool show(int year, int month);
    // Shows the day's month and selects the day (a tap on a neighbouring month's day).
    bool showDay(Day day);
    // Selects a day of the shown month.
    void select(int day);
    void goToday();
    // Midnight (or the clock being set). The selection follows unless the user
    // picked another day; the shown month follows when it was today's.
    void setToday(Day today);

private:
    Day today_;
    Day selected_;
    int year_;
    int month_;
    bool picked_ = false;
};

}  // namespace app::calendar
