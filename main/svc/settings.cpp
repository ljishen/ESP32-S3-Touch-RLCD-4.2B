#include "svc/settings.h"

#include <atomic>
#include <charconv>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <vector>

#include "core/l10n.h"
#include "hal/device.h"
#include "hal/hal.h"
#include "hal/storage.h"

namespace svc::settings {

namespace {

constexpr const char* kNamespace = "settings";

// Every setting, its type and its default. Booleans are integers 0 / 1.
struct Entry {
    const char* key;
    bool text;
    int number;
    const char* string;
};
constexpr Entry kTable[] = {
    {key::kSetupDone, false, 0, ""},
    {key::kLanguage, true, 0, "zh"},
    {key::kAppearance, false, 0, ""},
    {key::kAutoLockSec, false, 60, ""},
    {key::kStandbyPage, false, 0, ""},
    {key::kStandbyFace, false, 0, ""},
    {key::kStandbyPhoto, true, 0, ""},
    {key::kTime24h, false, 1, ""},
    {key::kTimeAuto, false, 1, ""},
    {key::kTimeZone, true, 0, "Asia/Shanghai"},
    {key::kFahrenheit, false, 0, ""},
    {key::kVolume, false, 60, ""},
    {key::kTouchSounds, false, 0, ""},
    {key::kHourlyChime, false, 0, ""},
    {key::kDoNotDisturb, false, 0, ""},
    {key::kDndScheduled, false, 0, ""},
    {key::kDndFromMin, false, 22 * 60, ""},
    {key::kDndToMin, false, 7 * 60, ""},
    {key::kLowPower, false, 0, ""},
    {key::kWifiEnabled, false, 1, ""},
    {key::kAssistantEnabled, false, 1, ""},
    {key::kWakeWord, false, 1, ""},
    {key::kWeatherAuto, false, 1, ""},
    {key::kWeatherCity, true, 0, ""},
    {key::kWeatherLat, true, 0, ""},
    {key::kWeatherLon, true, 0, ""},
    {key::kAmapKey, true, 0, ""},
    {key::kLastStation, false, 0, ""},
};
constexpr size_t kCount = sizeof(kTable) / sizeof(kTable[0]);

struct Value {
    int number = 0;
    std::string text;
};

std::mutex gMutex;
Value gValues[kCount];
bool gLoaded = false;
std::atomic<uint32_t> gVersion{0};

// Unknown keys are a programming error; they read as 0 / "" and writes are dropped.
int indexOf(const char* key) {
    for (size_t i = 0; i < kCount; ++i) {
        if (std::strcmp(kTable[i].key, key) == 0) return static_cast<int>(i);
    }
    return -1;
}

void loadLocked() {
    for (size_t i = 0; i < kCount; ++i) {
        const Entry& entry = kTable[i];
        gValues[i] = {entry.number, entry.string};
        if (entry.text) {
            hal::kv::getString(kNamespace, entry.key, gValues[i].text);
        } else {
            int64_t stored = 0;
            if (hal::kv::getInt(kNamespace, entry.key, stored)) gValues[i].number = static_cast<int>(stored);
        }
    }
    gLoaded = true;
}

void applyLanguage(const std::string& code) {
    core::setLanguage(code == "en" ? core::Language::English : core::Language::Chinese);
}

Value read(const char* key) {
    const int index = indexOf(key);
    if (index < 0) return {};
    std::lock_guard lock(gMutex);
    if (!gLoaded) loadLocked();
    return gValues[index];
}

void write(const char* key, const Value& value) {
    const int index = indexOf(key);
    if (index < 0) return;
    const Entry& entry = kTable[index];
    {
        std::lock_guard lock(gMutex);
        if (!gLoaded) loadLocked();
        Value& current = gValues[index];
        if (entry.text ? current.text == value.text : current.number == value.number) return;
        current = value;
        if (entry.text) {
            hal::kv::setString(kNamespace, entry.key, value.text);
        } else {
            hal::kv::setInt(kNamespace, entry.key, value.number);
        }
    }
    if (std::strcmp(entry.key, key::kLanguage) == 0) applyLanguage(value.text);
    gVersion.fetch_add(1);
    hal::wakeUi();
}

void removeTree(const std::string& virtualDir) {
    std::vector<hal::fs::Entry> entries;
    if (!hal::fs::list(virtualDir, entries)) return;
    for (const auto& entry : entries) {
        const std::string child = virtualDir + "/" + entry.name;
        if (entry.directory) removeTree(child);
        std::remove(hal::fs::path(child).c_str());
    }
}

}  // namespace

void begin() {
    std::string language;
    {
        std::lock_guard lock(gMutex);
        loadLocked();
        language = gValues[indexOf(key::kLanguage)].text;
    }
    applyLanguage(language);
}

int getInt(const char* key) {
    return read(key).number;
}

bool getBool(const char* key) {
    return read(key).number != 0;
}

// The text accessors also work on numeric settings, as decimal text, so the debug
// console's `set` / `get` need not know a key's type.
std::string getString(const char* key) {
    const int index = indexOf(key);
    if (index < 0) return {};
    const Value value = read(key);
    return kTable[index].text ? value.text : std::to_string(value.number);
}

void setInt(const char* key, int value) {
    write(key, {value, std::to_string(value)});
}

void setBool(const char* key, bool value) {
    setInt(key, value ? 1 : 0);
}

void setString(const char* key, const std::string& value) {
    int number = 0;
    std::from_chars(value.data(), value.data() + value.size(), number);
    write(key, {number, value});
}

uint32_t version() {
    return gVersion.load();
}

void resetAll() {
    for (const Entry& entry : kTable) {
        if (std::strcmp(entry.key, key::kSetupDone) != 0) write(entry.key, {entry.number, entry.string});
    }
}

void factoryReset() {
    hal::kv::wipe();
    removeTree("/data");
    hal::sys::reboot();
}

}  // namespace svc::settings
