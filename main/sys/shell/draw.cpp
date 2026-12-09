#include <cmath>
#include <cstring>

#include "gfx/icons.h"
#include "sys/shell/parts.h"

namespace sys::shell {

namespace {

struct NamedIcon {
    const char* name;
    const gfx::Bitmap* px12;
    const gfx::Bitmap* px24;
    const gfx::Bitmap* px32;
    const char* app;
};

namespace i = gfx::icon;
// Names as services give them: the icon's name in assets/icons.txt without the
// "_fill" and size suffixes.
const NamedIcon kIcons[] = {
    {"timer", &i::timer_12, &i::timer_24, nullptr, "clock"},
    {"alarm", &i::alarm_fill_12, &i::alarm_fill_24, nullptr, "clock"},
    {"music_note", &i::music_note_12, &i::music_note_2_24, nullptr, "music"},
    {"mic", &i::mic_fill_12, &i::mic_fill_24, &i::mic_fill_32, nullptr},
    {"waveform", nullptr, &i::waveform_24, &i::waveform_32, nullptr},
    {"bell", &i::bell_fill_12, &i::bell_fill_24, nullptr, nullptr},
    {"sparkles", nullptr, &i::sparkles_24, nullptr, nullptr},
    {"wifi", nullptr, &i::wifi_24, nullptr, "settings"},
    {"battery", nullptr, &i::battery_25_24, nullptr, "settings"},
    {"arrow_down_circle", nullptr, nullptr, nullptr, "settings"},
    {"photo", nullptr, &i::photo_fill_24, nullptr, "photos"},
    {"house", nullptr, &i::house_fill_24, nullptr, "home"},
    {"thermometer", nullptr, &i::thermometer_24, &i::thermometer_32, "home"},
    {"drop", nullptr, &i::drop_fill_24, &i::drop_fill_32, "home"},
    {"moon", &i::moon_fill_12, &i::moon_fill_24, &i::moon_fill_32, "weather"},
    {"sun_max", nullptr, &i::sun_max_fill_24, &i::sun_max_fill_32, "weather"},
    {"cloud", nullptr, nullptr, &i::cloud_fill_32, "weather"},
    {"cloud_sun", nullptr, nullptr, &i::cloud_sun_fill_32, "weather"},
    {"cloud_moon", nullptr, nullptr, &i::cloud_moon_fill_32, "weather"},
    {"cloud_rain", nullptr, nullptr, &i::cloud_rain_fill_32, "weather"},
    {"cloud_drizzle", nullptr, nullptr, &i::cloud_drizzle_fill_32, "weather"},
    {"cloud_heavyrain", nullptr, nullptr, &i::cloud_heavyrain_fill_32, "weather"},
    {"cloud_bolt", nullptr, nullptr, &i::cloud_bolt_fill_32, "weather"},
    {"cloud_bolt_rain", nullptr, nullptr, &i::cloud_bolt_rain_fill_32, "weather"},
    {"cloud_snow", nullptr, nullptr, &i::cloud_snow_fill_32, "weather"},
    {"cloud_sleet", nullptr, nullptr, &i::cloud_sleet_fill_32, "weather"},
    {"cloud_hail", nullptr, nullptr, &i::cloud_hail_fill_32, "weather"},
    {"cloud_fog", nullptr, nullptr, &i::cloud_fog_fill_32, "weather"},
    {"sun_haze", nullptr, nullptr, &i::sun_haze_fill_32, "weather"},
    {"sun_dust", nullptr, nullptr, &i::sun_dust_fill_32, "weather"},
    {"wind", nullptr, nullptr, &i::wind_32, "weather"},
    {"snow", nullptr, nullptr, &i::snow_32, "weather"},
};

const NamedIcon* find(std::string_view name) {
    if (name.ends_with("_fill")) name.remove_suffix(5);
    for (const NamedIcon& icon : kIcons) {
        if (name == icon.name) return &icon;
    }
    return nullptr;
}

}  // namespace

const gfx::Bitmap* iconNamed(std::string_view name, int size) {
    const NamedIcon* icon = find(name);
    if (icon == nullptr) return nullptr;
    return size == 12 ? icon->px12 : size == 24 ? icon->px24 : icon->px32;
}

const char* appForIcon(std::string_view name) {
    const NamedIcon* icon = find(name);
    return icon != nullptr ? icon->app : nullptr;
}

void drawBattery(gfx::Canvas& c, int x, int y, int percent, gfx::Paint paint) {
    constexpr int kBody = kBatteryWidth - 3;
    c.strokeRoundRect({x, y, kBody, kBatteryHeight}, 3, paint);
    c.fillRect({x + kBody + 1, y + 4, 2, 4}, paint);
    int room = kBody - 4;
    int level = std::clamp((room * percent + 50) / 100, percent > 0 ? 2 : 0, room);
    if (level > 0) c.fillRoundRect({x + 2, y + 2, level, kBatteryHeight - 4}, 1, paint);
}

void maskCorners(gfx::Canvas& c, core::Rect r, int radius, gfx::Paint paint) {
    radius = std::min({radius, r.w / 2, r.h / 2});
    for (int row = 0; row < radius; ++row) {
        // Pixels of this row whose centres lie outside the corner's circle.
        float dy = radius - row - 0.5f;
        int cut = radius - static_cast<int>(std::floor(std::sqrt(radius * radius - dy * dy) + 0.5f));
        if (cut <= 0) continue;
        for (int y : {r.y + row, r.bottom() - 1 - row}) {
            c.hline(r.x, y, cut, paint);
            c.hline(r.right() - cut, y, cut, paint);
        }
    }
}

void Repeater::start(uint32_t periodMs, std::function<void()> fn) {
    stop();
    id_ = sys::every(periodMs, std::move(fn));
}

void Repeater::stop() {
    if (id_ != 0) sys::cancel(id_);
    id_ = 0;
}

}  // namespace sys::shell
