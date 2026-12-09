#include "apps/calendar/month_model.h"

#include "core/datetime.h"

namespace app::calendar {

int firstColumn(int year, int month) {
    return (core::weekdayOf(year, month, 1) + 6) % 7;  // weekdayOf: 0 = Sunday
}

int weeksNeeded(int year, int month) {
    return (firstColumn(year, month) + core::daysInMonth(year, month) + 6) / 7;
}

int64_t daysBetween(Day from, Day to) {
    return core::daysFromCivil(to.year, to.month, to.day) -
           core::daysFromCivil(from.year, from.month, from.day);
}

MonthModel::MonthModel(Day today)
    : today_(today), selected_(today), year_(today.year), month_(today.month) {}

int MonthModel::dayAt(int cell) const {
    int day = cell - firstColumn(year_, month_) + 1;
    return day >= 1 && day <= core::daysInMonth(year_, month_) ? day : 0;
}

Day MonthModel::dateAt(int cell) const {
    core::DateTime first;
    first.year = year_;
    first.month = month_;
    first.day = 1 + cell - firstColumn(year_, month_);  // out-of-range days carry
    core::DateTime date = core::toCivil(core::fromCivil(first));
    return {date.year, date.month, date.day};
}

bool MonthModel::canStep(int delta) const {
    int index = year_ * 12 + (month_ - 1) + delta;
    return index >= kFirstYear * 12 && index < (kLastYear + 1) * 12;
}

bool MonthModel::step(int delta) {
    if (!canStep(delta)) return false;
    int index = year_ * 12 + (month_ - 1) + delta;
    return show(index / 12, index % 12 + 1);
}

bool MonthModel::show(int year, int month) {
    if (year < kFirstYear || year > kLastYear || month < 1 || month > 12) return false;
    year_ = year;
    month_ = month;
    if (year == today_.year && month == today_.month) {
        selected_ = today_;
        picked_ = false;
    } else {
        selected_ = {year, month, 1};
        picked_ = true;
    }
    return true;
}

bool MonthModel::showDay(Day day) {
    if (day.day < 1 || day.day > core::daysInMonth(day.year, day.month)) return false;
    if (!show(day.year, day.month)) return false;
    select(day.day);
    return true;
}

void MonthModel::select(int day) {
    if (day < 1 || day > core::daysInMonth(year_, month_)) return;
    selected_ = {year_, month_, day};
    picked_ = selected_ != today_;
}

void MonthModel::goToday() {
    show(today_.year, today_.month);
}

void MonthModel::setToday(Day today) {
    if (today == today_) return;
    bool onTodaysMonth = year_ == today_.year && month_ == today_.month;
    today_ = today;
    if (picked_) {
        // Picking the day that has now become today hands the selection back.
        picked_ = selected_ != today_;
        return;
    }
    selected_ = today_;
    if (onTodaysMonth) {
        year_ = today_.year;
        month_ = today_.month;
    }
}

}  // namespace app::calendar
