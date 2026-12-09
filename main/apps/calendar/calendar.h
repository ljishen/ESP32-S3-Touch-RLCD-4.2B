// Calendar: a month grid with the lunar date under each day.
#pragma once

#include <memory>
#include <string>

#include "apps/calendar/month_model.h"
#include "ui/screen.h"

namespace app::calendar {

std::unique_ptr<ui::Screen> makeRoot();

// The detail line under the grid. "丙午马年 冬月十四 · 冬至" / "Month 11 Day 14 · Winter
// Solstice · Bingwu Horse": the lunar date, with the solar term and the festival
// when the day has them. Empty outside the lunar tables.
std::string lunarDetail(Day day);
// "今天", "明天", "3 天后", "5 天前" / "Today", "Tomorrow", "in 3 days", "5 days ago".
std::string relativeDay(Day today, Day day);

}  // namespace app::calendar
