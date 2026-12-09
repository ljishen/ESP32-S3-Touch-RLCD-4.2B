#include "apps/weather/weather_model.h"

#include <algorithm>
#include <cmath>

#include "core/datetime.h"
#include "core/l10n.h"
#include "gfx/icons.h"

namespace app::weather {

namespace {

std::string count(int64_t n) {
    return std::to_string(n);
}

}  // namespace

Mode modeFor(const wx::Snapshot& snapshot, bool connected) {
    if (snapshot.hasData) return Mode::Content;
    if (!connected) return Mode::Offline;
    return snapshot.state == wx::State::Failed ? Mode::Failed : Mode::Loading;
}

const char* modeName(Mode mode) {
    switch (mode) {
        case Mode::Loading: return "loading";
        case Mode::Offline: return "offline";
        case Mode::Failed: return "failed";
        case Mode::Content: break;
    }
    return "content";
}

std::string updatedAgo(int64_t updatedAt, int64_t now) {
    int64_t minutes = std::max<int64_t>(0, now - updatedAt) / 60;
    if (minutes < 1) return L("刚刚更新", "Updated just now");
    if (minutes < 60) {
        return L("", "Updated ") + count(minutes) + L(" 分钟前更新", minutes == 1 ? " minute ago" : " minutes ago");
    }
    if (int64_t hours = minutes / 60; hours < 24) {
        return L("", "Updated ") + count(hours) + L(" 小时前更新", hours == 1 ? " hour ago" : " hours ago");
    }
    int64_t days = minutes / (60 * 24);
    return L("", "Updated ") + count(days) + L(" 天前更新", days == 1 ? " day ago" : " days ago");
}

std::string noticeText(const wx::Snapshot& snapshot, bool connected, int64_t now) {
    if (!snapshot.hasData) return {};
    std::string age = updatedAgo(snapshot.updatedAt, now);
    if (!connected) return std::string(L("无网络", "No network")) + " · " + age;
    if (snapshot.state == wx::State::Failed) return std::string(L("更新失败", "Update failed")) + " · " + age;
    return snapshot.stale ? age : std::string();
}

std::string placeTime(const wx::Forecast& forecast, int64_t utc, bool use24h) {
    return core::formatTime(core::toCivil(utc, forecast.utcOffsetSeconds), use24h);
}

std::string placeTimeOfDay(const wx::Forecast& forecast, int64_t utc, bool use24h) {
    return core::formatTimeOfDay(core::toCivil(utc, forecast.utcOffsetSeconds), use24h);
}

std::vector<HourCell> hourCells(const wx::Forecast& forecast, bool use24h, int64_t now) {
    std::vector<HourCell> cells;
    const size_t first = wx::hourAt(forecast, now);
    for (size_t i = first; i < wx::kHours; ++i) {
        const wx::Hour& hour = forecast.hours[i];
        core::DateTime local = core::toCivil(hour.time, forecast.utcOffsetSeconds);
        HourCell cell;
        if (i == first) {
            cell.label = L("现在", "Now");
        } else if (use24h) {
            cell.label = count(local.hour) + L("时", ":00");
        } else {
            // "下午3" / "3PM": "下午10时" would not fit a column.
            int twelve = local.hour % 12 == 0 ? 12 : local.hour % 12;
            cell.label = std::string(L(core::periodName(local), "")) + count(twelve) +
                         L("", local.hour < 12 ? "AM" : "PM");
        }
        cell.value = wx::formatTemperature(hour.temperatureC);
        cell.condition = hour.condition;
        cell.isDay = hour.isDay;
        if (hour.precipitationPercent >= kPrecipitationShown) cell.precipitationPercent = hour.precipitationPercent;
        cells.push_back(std::move(cell));

        // The sun rises or sets during this hour: its own column follows.
        for (const wx::Day& day : forecast.days) {
            for (bool rise : {true, false}) {
                int64_t at = rise ? day.sunrise : day.sunset;
                if (at < hour.time || at >= hour.time + 3600) continue;
                HourCell sun;
                sun.kind = rise ? HourCell::Kind::Sunrise : HourCell::Kind::Sunset;
                sun.label = placeTime(forecast, at, use24h);
                sun.value = rise ? L("日出", "Sunrise") : L("日落", "Sunset");
                cells.push_back(std::move(sun));
            }
        }
    }
    return cells;
}

std::vector<DayRow> dayRows(const wx::Forecast& forecast, int64_t now) {
    const size_t first = wx::dayAt(forecast, now);
    float coldest = forecast.days[0].minC, warmest = forecast.days[0].maxC;
    for (const wx::Day& day : forecast.days) {
        coldest = std::min(coldest, day.minC);
        warmest = std::max(warmest, day.maxC);
    }
    float span = std::max(1.0f, warmest - coldest);
    auto at = [&](float celsius) { return std::clamp((celsius - coldest) / span, 0.0f, 1.0f); };

    std::vector<DayRow> rows;
    for (size_t i = first; i < wx::kDays; ++i) {
        const wx::Day& day = forecast.days[i];
        DayRow row;
        row.name = i == first ? L("今天", "Today")
                              : core::weekdayShortName(core::toCivil(day.date, forecast.utcOffsetSeconds).weekday);
        row.condition = day.condition;
        row.low = wx::formatTemperature(day.minC);
        row.high = wx::formatTemperature(day.maxC);
        if (day.precipitationPercent >= kPrecipitationShown) row.precipitationPercent = day.precipitationPercent;
        row.lowAt = at(day.minC);
        row.highAt = at(day.maxC);
        if (i == 0) {
            row.hasMarker = true;
            row.markerAt = at(forecast.current.temperatureC);
        }
        rows.push_back(std::move(row));
    }
    return rows;
}

float aqiFraction(int usAqi) {
    // Upper bound of each category; the scale ends at 500.
    static constexpr int kBounds[] = {0, 50, 100, 150, 200, 300, 500};
    int aqi = std::clamp(usAqi, 0, 500);
    for (int i = 0; i < 6; ++i) {
        if (aqi <= kBounds[i + 1]) {
            return (i + static_cast<float>(aqi - kBounds[i]) / (kBounds[i + 1] - kBounds[i])) / 6.0f;
        }
    }
    return 1.0f;
}

const char* uvCategoryName(float uvIndex) {
    long uv = std::lround(uvIndex);
    if (uv <= 2) return L("低", "Low");
    if (uv <= 5) return L("中等", "Moderate");
    if (uv <= 7) return L("高", "High");
    if (uv <= 10) return L("很高", "Very High");
    return L("极高", "Extreme");
}

const char* humidityNote(int percent) {
    if (percent < 30) return L("干燥", "Dry");
    if (percent <= 60) return L("舒适", "Comfortable");
    if (percent <= 80) return L("潮湿", "Humid");
    return L("非常潮湿", "Very humid");
}

const gfx::Bitmap& conditionIcon(wx::Condition condition, bool day, int size) {
    namespace icon = gfx::icon;
    // Columns: 20, 32, 56. The order follows svc::weather::conditionIconName.
    struct Set {
        const gfx::Bitmap* sizes[3];
    };
#define WEATHER_ICON(name) Set{{&icon::name##_20, &icon::name##_32, &icon::name##_56}}
    auto pick = [&]() -> Set {
        using C = wx::Condition;
        switch (condition) {
            case C::Clear: return day ? WEATHER_ICON(sun_max_fill) : WEATHER_ICON(moon_fill);
            case C::PartlyCloudy: return day ? WEATHER_ICON(cloud_sun_fill) : WEATHER_ICON(cloud_moon_fill);
            case C::Fog: return WEATHER_ICON(cloud_fog_fill);
            case C::Drizzle: return WEATHER_ICON(cloud_drizzle_fill);
            case C::Rain: return WEATHER_ICON(cloud_rain_fill);
            case C::HeavyRain: return WEATHER_ICON(cloud_heavyrain_fill);
            case C::FreezingRain:
            case C::Sleet: return WEATHER_ICON(cloud_sleet_fill);
            case C::Snow: return WEATHER_ICON(cloud_snow_fill);
            case C::HeavySnow: return WEATHER_ICON(snow);
            case C::Thunderstorm: return WEATHER_ICON(cloud_bolt_fill);
            case C::ThunderHail: return WEATHER_ICON(cloud_bolt_rain_fill);
            case C::Cloudy:
            case C::Unknown: break;
        }
        return WEATHER_ICON(cloud_fill);
    };
#undef WEATHER_ICON
    return *pick().sizes[size >= 56 ? 2 : size >= 32 ? 1 : 0];
}

}  // namespace app::weather
