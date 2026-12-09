// What the Weather screens show, as plain data derived from a service snapshot:
// no drawing and no clock, so it can be tested without a screen.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "gfx/canvas.h"
#include "svc/weather.h"

namespace app::weather {

namespace wx = svc::weather;

// Which of its faces the main screen shows.
enum class Mode : uint8_t { Loading, Offline, Failed, Content };
// Data, once there is any, stays on screen through later failures.
Mode modeFor(const wx::Snapshot& snapshot, bool connected);
const char* modeName(Mode mode);  // "loading", "offline", "failed", "content"

// The line under the current conditions when the data cannot be trusted to be
// current: "无网络 · 42 分钟前更新", "更新失败 · ...", or just the age once stale.
// Empty while all is well.
std::string noticeText(const wx::Snapshot& snapshot, bool connected, int64_t now);
// "刚刚更新", "5 分钟前更新", "3 小时前更新", "2 天前更新".
std::string updatedAgo(int64_t updatedAt, int64_t now);

// One column of the hourly strip: an hour, or the sunrise or sunset that falls
// inside the hour before it.
struct HourCell {
    enum class Kind : uint8_t { Hour, Sunrise, Sunset };
    Kind kind = Kind::Hour;
    std::string label;  // "现在", "22时", "06:59"
    std::string value;  // "24°", "日出"
    wx::Condition condition = wx::Condition::Unknown;
    bool isDay = true;
    int precipitationPercent = 0;  // 0 when not worth showing
};
// From the hour that `now` (UTC) is in: a forecast that has aged since it was
// fetched does not show past hours, nor call one of them "Now".
std::vector<HourCell> hourCells(const wx::Forecast& forecast, bool use24h, int64_t now);

// A chance of rain below this is left out of the strip and the list.
inline constexpr int kPrecipitationShown = 30;

struct DayRow {
    std::string name;  // "今天", "周四"
    wx::Condition condition = wx::Condition::Unknown;
    std::string low;
    std::string high;
    int precipitationPercent = 0;  // as in HourCell
    // The day's range as fractions of the week's coldest-to-warmest span.
    float lowAt = 0;
    float highAt = 1;
    bool hasMarker = false;  // today: where the current temperature sits
    float markerAt = 0;
};
// From the day that `now` is in at the place; "Today" is that day.
std::vector<DayRow> dayRows(const wx::Forecast& forecast, int64_t now);

// Position 0..1 on the air quality scale, whose six categories are equally wide.
float aqiFraction(int usAqi);
const char* uvCategoryName(float uvIndex);
const char* humidityNote(int percent);
// "06:59" at the forecast place, whatever zone the device is in.
std::string placeTime(const wx::Forecast& forecast, int64_t utc, bool use24h);
// The same with the period in 12-hour form ("下午5:39"), where there is room for it.
std::string placeTimeOfDay(const wx::Forecast& forecast, int64_t utc, bool use24h);

// size: 20, 32 or 56.
const gfx::Bitmap& conditionIcon(wx::Condition condition, bool day, int size);

}  // namespace app::weather
