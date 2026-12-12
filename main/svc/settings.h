// User settings: typed values over hal::kv with defaults and change tracking.
// Thread-safe. Values are cached after the first read.
#pragma once

#include <cstdint>
#include <string>

namespace svc::settings {

// Loads the cache and applies settings that live elsewhere (language).
void begin();

int getInt(const char* key);
bool getBool(const char* key);
std::string getString(const char* key);
void setInt(const char* key, int value);
void setBool(const char* key, bool value);
void setString(const char* key, const std::string& value);

// Bumped on every change, for screens that mirror settings.
uint32_t version();
// Puts every setting back to its default. The device stays set up, and other
// services' data (known networks, alarms, the assistant's binding) is kept.
void resetAll();
// Erases everything, including other services' data, and reboots.
[[noreturn]] void factoryReset();

// Keys. Defaults are defined next to the table in settings.cpp.
namespace key {
inline constexpr const char* kSetupDone = "setup_done";      // bool, false
inline constexpr const char* kLanguage = "language";         // "zh" | "en", "zh"
inline constexpr const char* kAppearance = "appearance";     // 0 light, 1 dark, 2 automatic (dark from sunset to sunrise); 0
inline constexpr const char* kAutoLockSec = "autolock";      // 30, 60, 120, 300, 0 = never; 60
inline constexpr const char* kStandbyPage = "sb_page";       // 0 widgets, 1 clock, 2 photo; 0
inline constexpr const char* kStandbyFace = "sb_face";       // 0 digital, 1 analog, 2 world; 0
inline constexpr const char* kStandbyPhoto = "sb_photo";     // photo id, ""
inline constexpr const char* kTime24h = "time_24h";          // bool, true
inline constexpr const char* kTimeAuto = "time_auto";        // bool, true (set from the network)
inline constexpr const char* kTimeZone = "time_zone";        // zone id from core/datetime.h, "Asia/Shanghai"
inline constexpr const char* kFahrenheit = "fahrenheit";     // bool, false
inline constexpr const char* kVolume = "volume";             // 0..100, 60
inline constexpr const char* kTouchSounds = "touch_snd";     // bool, false
inline constexpr const char* kHourlyChime = "chime";         // bool, false
inline constexpr const char* kDoNotDisturb = "dnd";          // bool, false
inline constexpr const char* kDndScheduled = "dnd_sched";    // bool, false
inline constexpr const char* kDndFromMin = "dnd_from";       // minutes after midnight, 1320 (22:00)
inline constexpr const char* kDndToMin = "dnd_to";           // 420 (07:00)
inline constexpr const char* kLowPower = "low_power";        // bool, false
inline constexpr const char* kWifiEnabled = "wifi_on";       // bool, true
inline constexpr const char* kAssistantEnabled = "asst_on";  // bool, true
inline constexpr const char* kWakeWord = "asst_wake";        // bool, true
inline constexpr const char* kWeatherAuto = "wx_auto";       // bool, true (locate by IP)
inline constexpr const char* kWeatherCity = "wx_city";       // display name, ""
inline constexpr const char* kWeatherLat = "wx_lat";         // string decimal degrees, ""
inline constexpr const char* kWeatherLon = "wx_lon";         // ""
inline constexpr const char* kAmapKey = "wx_amap_key";       // AMap Web service key for place search, ""
inline constexpr const char* kLastStation = "radio_last";    // int index, 0
}  // namespace key

}  // namespace svc::settings
