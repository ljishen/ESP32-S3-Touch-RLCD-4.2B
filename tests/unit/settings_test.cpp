#include <cstdio>
#include <string>

#include "core/l10n.h"
#include "hal/storage.h"
#include "platform/host/host.h"
#include "svc/settings.h"
#include "test.h"

namespace settings = svc::settings;
namespace key = svc::settings::key;

TEST(settings_defaults) {
    host::reset();
    settings::begin();
    CHECK(!settings::getBool(key::kSetupDone));
    CHECK_EQ(settings::getString(key::kLanguage), std::string("zh"));
    CHECK_EQ(settings::getInt(key::kAppearance), 0);
    CHECK_EQ(settings::getInt(key::kAutoLockSec), 60);
    CHECK(settings::getBool(key::kTime24h));
    CHECK(settings::getBool(key::kTimeAuto));
    CHECK_EQ(settings::getString(key::kTimeZone), std::string("Asia/Shanghai"));
    CHECK_EQ(settings::getInt(key::kVolume), 60);
    CHECK(!settings::getBool(key::kDoNotDisturb));
    CHECK_EQ(settings::getInt(key::kDndFromMin), 1320);
    CHECK_EQ(settings::getInt(key::kDndToMin), 420);
    CHECK(settings::getBool(key::kWifiEnabled));
    CHECK(settings::getBool(key::kWakeWord));
    CHECK_EQ(settings::getString(key::kWeatherCity), std::string());
    CHECK_EQ(settings::getInt(key::kLastStation), 0);
    CHECK(core::language() == core::Language::Chinese);
}

TEST(settings_write_through_and_reload) {
    host::reset();
    settings::begin();
    settings::setInt(key::kVolume, 35);
    settings::setBool(key::kDoNotDisturb, true);
    settings::setString(key::kWeatherCity, "上海");
    int64_t stored = 0;
    CHECK(hal::kv::getInt("settings", key::kVolume, stored));
    CHECK_EQ(stored, int64_t{35});
    std::string text;
    CHECK(hal::kv::getString("settings", key::kWeatherCity, text));
    CHECK_EQ(text, std::string("上海"));

    // A reboot reads the stored values back; untouched keys keep their defaults.
    hal::kv::setInt("settings", key::kAutoLockSec, 300);
    settings::begin();
    CHECK_EQ(settings::getInt(key::kVolume), 35);
    CHECK(settings::getBool(key::kDoNotDisturb));
    CHECK_EQ(settings::getString(key::kWeatherCity), std::string("上海"));
    CHECK_EQ(settings::getInt(key::kAutoLockSec), 300);
    CHECK_EQ(settings::getInt(key::kDndToMin), 420);
}

TEST(settings_version_counts_changes_only) {
    host::reset();
    settings::begin();
    const uint32_t before = settings::version();
    settings::setInt(key::kVolume, 60);  // the default: nothing changes
    settings::setBool(key::kTime24h, true);
    CHECK_EQ(settings::version(), before);
    int64_t stored = 0;
    CHECK(!hal::kv::getInt("settings", key::kVolume, stored));
    settings::setInt(key::kVolume, 61);
    CHECK_EQ(settings::version(), before + 1);
    settings::setInt(key::kVolume, 61);
    CHECK_EQ(settings::version(), before + 1);
    settings::setString(key::kTimeZone, "Asia/Tokyo");
    CHECK_EQ(settings::version(), before + 2);
}

TEST(settings_language_follows) {
    host::reset();
    settings::begin();
    settings::setString(key::kLanguage, "en");
    CHECK(core::language() == core::Language::English);
    CHECK_EQ(std::string(L("设置", "Settings")), std::string("Settings"));
    core::setLanguage(core::Language::Chinese);
    settings::begin();  // applies the stored language at boot
    CHECK(core::language() == core::Language::English);
    settings::setString(key::kLanguage, "zh");
    CHECK(core::language() == core::Language::Chinese);
}

TEST(settings_text_access_to_numbers_and_unknown_keys) {
    host::reset();
    settings::begin();
    CHECK_EQ(settings::getString(key::kVolume), std::string("60"));
    settings::setString(key::kVolume, "25");
    CHECK_EQ(settings::getInt(key::kVolume), 25);
    settings::setString(key::kTime24h, "0");
    CHECK(!settings::getBool(key::kTime24h));

    const uint32_t before = settings::version();
    settings::setInt("no_such_key", 5);
    settings::setString("no_such_key", "x");
    CHECK_EQ(settings::getInt("no_such_key"), 0);
    CHECK_EQ(settings::getString("no_such_key"), std::string());
    CHECK_EQ(settings::version(), before);
}

TEST(settings_factory_reset_erases_everything_and_reboots) {
    host::reset();
    settings::begin();
    settings::setInt(key::kVolume, 10);
    hal::kv::setString("wifi", "known", "[]");
    std::FILE* file = std::fopen(hal::fs::path("/data/climate.bin").c_str(), "wb");
    CHECK(file != nullptr);
    if (file != nullptr) std::fclose(file);

    CHECK(!host::rebootRequested());
    CHECK(host::catchReboot([] { settings::factoryReset(); }));
    CHECK(host::rebootRequested());
    std::string text;
    int64_t stored = 0;
    CHECK(!hal::kv::getString("wifi", "known", text));
    CHECK(!hal::kv::getInt("settings", key::kVolume, stored));
    std::vector<hal::fs::Entry> entries;
    CHECK(hal::fs::list("/data", entries));
    CHECK(entries.empty());
    settings::begin();
    CHECK_EQ(settings::getInt(key::kVolume), 60);
}
