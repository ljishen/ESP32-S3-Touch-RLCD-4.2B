// The Settings app: its text helpers, the settings reset it relies on, and the
// screens driven on a navigation stack without the shell, for the states the
// simulator scenario (tests/ui/test_settings.py) cannot hold still or reach.
#include <memory>
#include <set>
#include <string>

#include "apps/settings/format.h"
#include "apps/settings/pages.h"
#include "apps/settings/settings_app.h"
#include "core/json.h"
#include "core/l10n.h"
#include "core/sha256.h"
#include "platform/host/host.h"
#include "svc/assistant.h"
#include "svc/audio.h"
#include "svc/battery.h"
#include "svc/clock.h"
#include "svc/network.h"
#include "svc/notify.h"
#include "svc/photos.h"
#include "svc/settings.h"
#include "svc/update.h"
#include "svc/weather.h"
#include "sys/runtime.h"
#include "test.h"
#include "ui/controls/alert.h"
#include "ui/sheet.h"
#include "ui_controls_test_util.h"

namespace {

namespace settings = svc::settings;
namespace key = svc::settings::key;
using app::settings::Page;

constexpr int64_t kNow = 1796737260;  // 2026-12-08 21:41 in Shanghai
constexpr const char* kImageUrl = "https://example.com/firmware.bin";

// The device with Settings open on a stack of its own, as the shell would hold it.
struct Rig {
    uitest::Stage stage;
    ui::NavStack nav;
    ui::ModalHost modals;
    std::string manifest;
    std::string image = std::string(50'000, 'F');
    std::function<void()> duringDownload;

    explicit Rig(int millivolts = 3950, bool card = true) {
        host::reset();
        host::setWallClock(kNow);
        host::setRtc(kNow, true);
        host::setBatteryMillivolts(millivolts);
        host::setSdPresent(card);
        host::setNetworks({{"Home", "", -55}});
        host::setHttpHandler([this](const hal::http::Request& request) {
            hal::http::Response response;
            response.status = 200;
            if (request.url.find("latest.json") != std::string::npos) {
                response.body = manifest;
            } else if (request.url == kImageUrl) {
                if (duringDownload) duringDownload();
                response.body = image;
            }
            if (response.body.empty()) response.status = 404;
            return response;
        });
        settings::begin();
        svc::clock::begin();
        svc::notify::begin();
        svc::battery::begin();
        svc::network::begin();
        svc::weather::begin();
        svc::update::begin();
        svc::audio::begin();
        svc::photos::begin();
        svc::assistant::begin();
        svc::network::join("Home", "");

        nav.frame = modals.frame = stage.root.bounds();
        nav.setInsets(20, 12);
        stage.root.add(&nav);
        stage.root.add(&modals);
        modals.makeCurrent();
        nav.push(app::settings::makeRoot(), false);
        run(2000);
    }

    void publish(const std::string& version) {
        core::Sha256 sha;
        sha.update(image.data(), image.size());
        manifest = core::Json::object()
                       .set("version", version)
                       .set("url", kImageUrl)
                       .set("size", static_cast<int64_t>(image.size()))
                       .set("sha256", sha.finishHex())
                       .set("notes", "Bug fixes.")
                       .dump();
        host::setOtaImageVersion(version);
    }

    // Frames as the UI loop runs them: timers, animation, tick, layout.
    void run(uint32_t ms) {
        for (uint32_t t = 0; t < ms; t += 20) {
            stage.rest(20);
            sys::runPending();
        }
    }

    // The list on screen: the page on top of the stack.
    ui::ListScreen* page() { return nav.top() != nullptr ? nav.top()->listScreen() : nullptr; }
    int find(const std::string& title) {
        ui::ListScreen* page = this->page();
        if (page == nullptr) return -1;
        for (size_t i = 0; i < page->list().rowCount(); ++i) {
            if (page->list().row(i).title == title) return static_cast<int>(i);
        }
        return -1;
    }
    bool has(const std::string& title) { return find(title) >= 0; }
    std::string value(const std::string& title) {
        int index = find(title);
        return index < 0 ? "<no row>" : page()->list().row(static_cast<size_t>(index)).value;
    }
    core::Point centre(int index) {
        ui::ListScreen* page = this->page();
        core::Rect frame = page->list().rowFrame(static_cast<size_t>(index));
        page->scroll().reveal(frame.y, frame.h, false);
        stage.layout();
        return page->list().toScreen({frame.midX(), frame.midY()});
    }
    bool tap(const std::string& title) {
        int index = find(title);
        if (index < 0) return false;
        stage.tap(centre(index));
        run(500);
        return true;
    }
    // The switch at the trailing end of a row.
    bool flip(const std::string& title) {
        int index = find(title);
        if (index < 0) return false;
        stage.tap(352, centre(index).y);
        run(500);
        return true;
    }
    std::string screen() { return nav.top()->title; }
};

}  // namespace

TEST(settings_app_formats_sizes_times_and_intervals) {
    using namespace app::settings;
    core::setLanguage(core::Language::Chinese);
    CHECK_EQ(formatBytes(0), "0 B");
    CHECK_EQ(formatBytes(640 * 1024), "640 KB");
    CHECK_EQ(formatBytes(2 * 1024 * 1024), "2.0 MB");
    CHECK_EQ(formatBytes(1992294), "1.9 MB");
    CHECK_EQ(formatBytes(8ull * 1024 * 1024 * 1024), "8.0 GB");
    CHECK_EQ(formatBytes(128ull * 1024 * 1024 * 1024), "128 GB");

    CHECK_EQ(timeOfDayText(22 * 60, true), "22:00");
    CHECK_EQ(timeOfDayText(7 * 60 + 5, true), "07:05");
    CHECK_EQ(timeOfDayText(22 * 60, false), "下午10:00");
    CHECK_EQ(timeOfDayText(0, false), "上午12:00");
    CHECK_EQ(timeOfDayText(1440 + 61, true), "01:01");
    CHECK_EQ(periodEndText(22 * 60, 7 * 60, true), "次日 07:00");
    CHECK_EQ(periodEndText(9 * 60, 17 * 60, true), "17:00");
    CHECK_EQ(periodEndText(9 * 60, 9 * 60, true), "次日 09:00");

    CHECK_EQ(autoLockText(0), "永不");
    CHECK_EQ(autoLockText(30), "30 秒");
    CHECK_EQ(autoLockText(60), "1 分钟");
    CHECK_EQ(autoLockText(300), "5 分钟");

    CHECK_EQ(groupedCode("135790"), "135 790");
    CHECK_EQ(groupedCode("1234"), "1234");
    CHECK_EQ(groupedCode("12345678"), "123 456 78");
    CHECK_EQ(groupedCode(""), "");

    CHECK_EQ(clampDay(2026, 2, 31), 28);
    CHECK_EQ(clampDay(2028, 2, 31), 29);
    CHECK_EQ(clampDay(2026, 11, 31), 30);
    CHECK_EQ(clampDay(2026, 12, 31), 31);
    CHECK_EQ(clampDay(2026, 12, 0), 1);

    CHECK_EQ(percentText(0.0f), "0%");
    CHECK_EQ(percentText(0.424f), "42%");
    CHECK_EQ(percentText(1.7f), "100%");
    CHECK_EQ(signalText(-48), "-48 dBm");

    core::setLanguage(core::Language::English);
    CHECK_EQ(timeOfDayText(22 * 60, false), "10:00 PM");
    CHECK_EQ(periodEndText(22 * 60, 7 * 60, false), "Next day 7:00 AM");
    CHECK_EQ(autoLockText(60), "1 minute");
    CHECK_EQ(autoLockText(120), "2 minutes");
    CHECK_EQ(autoLockText(30), "30 seconds");
    core::setLanguage(core::Language::Chinese);
}

TEST(settings_reset_all_restores_defaults_and_keeps_the_device_set_up) {
    host::reset();
    settings::begin();
    settings::setBool(key::kSetupDone, true);
    settings::setInt(key::kVolume, 15);
    settings::setBool(key::kDoNotDisturb, true);
    settings::setString(key::kTimeZone, "Asia/Tokyo");
    settings::setString(key::kLanguage, "en");
    settings::setString(key::kWeatherCity, "Paris");
    CHECK(core::language() == core::Language::English);
    const uint32_t before = settings::version();

    settings::resetAll();
    CHECK(settings::version() != before);
    CHECK_EQ(settings::getInt(key::kVolume), 60);
    CHECK(!settings::getBool(key::kDoNotDisturb));
    CHECK_EQ(settings::getString(key::kTimeZone), "Asia/Shanghai");
    CHECK_EQ(settings::getString(key::kWeatherCity), "");
    CHECK_EQ(settings::getString(key::kLanguage), "zh");
    CHECK(core::language() == core::Language::Chinese);
    CHECK(settings::getBool(key::kSetupDone));

    // The defaults are what is stored, not only what is cached.
    settings::begin();
    CHECK_EQ(settings::getInt(key::kVolume), 60);
    CHECK(settings::getBool(key::kSetupDone));

    // Nothing to do: nothing announced.
    const uint32_t rest = settings::version();
    settings::resetAll();
    CHECK_EQ(settings::version(), rest);
}

TEST(settings_app_root_mirrors_the_services_and_rests) {
    Rig rig;
    CHECK_EQ(rig.screen(), "设置");
    CHECK_EQ(rig.value("无线局域网"), "Home");
    CHECK_EQ(rig.value("电池"), "78%");
    CHECK_EQ(rig.value("显示"), "浅色");
    CHECK_EQ(rig.value("语音助手"), "开");

    // Nothing changes: nothing is redrawn.
    ui::clearScreenInvalid();
    rig.run(3000);
    CHECK(!ui::screenInvalid());

    // A change made elsewhere (Control Center) shows up.
    settings::setInt(key::kAppearance, 1);
    settings::setBool(key::kDoNotDisturb, true);
    svc::network::setEnabled(false);
    rig.run(100);
    CHECK(ui::screenInvalid());
    CHECK_EQ(rig.value("显示"), "深色");
    CHECK_EQ(rig.value("专注模式"), "勿扰模式");
    CHECK_EQ(rig.value("无线局域网"), "关闭");
}

TEST(settings_app_route_opens_wifi_from_anywhere) {
    Rig rig;
    CHECK(rig.tap("通用"));
    CHECK(rig.tap("关于本机"));
    CHECK_EQ(rig.nav.depth(), 3u);
    app::settings::openRoute(rig.nav, "wifi");
    rig.run(200);
    CHECK_EQ(rig.nav.depth(), 2u);
    CHECK_EQ(rig.screen(), "无线局域网");
    CHECK(rig.has("Home"));
    app::settings::openRoute(rig.nav, "nowhere");
    rig.run(200);
    CHECK_EQ(rig.nav.depth(), 2u);
}

// Every page the root and General lead to has a route (what the assistant opens),
// and the route shows the same page as the row.
TEST(settings_app_routes_reach_every_page_of_the_root_and_general) {
    Rig rig;
    std::set<std::string> linked;
    auto collect = [&] {
        ui::ListScreen* page = rig.page();
        for (size_t i = 0; i < page->list().rowCount(); ++i) {
            const ui::Row& row = page->list().row(i);
            if (row.accessory.kind == ui::Accessory::Kind::Chevron) linked.insert(row.title);
        }
    };
    collect();
    CHECK(rig.tap("通用"));
    collect();
    std::set<std::string> routed;
    for (const char* route : app::settings::routes()) {
        app::settings::openRoute(rig.nav, route);
        rig.run(200);
        routed.insert(rig.screen());
    }
    CHECK(routed == linked);
    CHECK_EQ(linked.size(), app::settings::routes().size());
}

TEST(settings_app_volume_slider_sets_the_volume_and_previews_it_once) {
    Rig rig;
    CHECK(rig.tap("声音"));
    CHECK_EQ(svc::audio::volume(), 60);
    core::Point row = rig.centre(0);
    rig.stage.finger.down(228, row.y);
    rig.stage.finger.move(100, 0, 10);
    // Still moving: the level follows, no sound yet.
    CHECK(svc::audio::volume() > 85);
    CHECK_EQ(host::volume(), svc::audio::volume());
    CHECK_EQ(host::activePcmVoices(), 0);
    rig.stage.finger.up();
    rig.run(240);
    CHECK_EQ(host::activePcmVoices(), 1);
    CHECK_EQ(settings::getInt(key::kVolume), svc::audio::volume());

    // Leaving the screen drops a preview that has not played yet.
    rig.run(2000);
    int voices = host::activePcmVoices();
    rig.stage.drag(300, row.y, -60, 0);
    rig.nav.pop(false);
    rig.run(600);
    CHECK_EQ(host::activePcmVoices(), voices);
}

TEST(settings_app_battery_reports_a_low_cell) {
    Rig rig(3500);
    CHECK(svc::battery::snapshot().low);
    CHECK(rig.tap("电池"));
    CHECK_EQ(rig.value("状态"), "电量不足");
    CHECK_EQ(rig.value("电压"), "3.50 V");
    // The mode is forced on; the switch shows what the user asked for.
    CHECK(svc::battery::lowPowerMode());
    CHECK(!settings::getBool(key::kLowPower));
    CHECK(rig.flip("低电量模式"));
    CHECK(settings::getBool(key::kLowPower));

    // The page follows the cell.
    host::setBatteryMillivolts(3950);
    rig.run(61000);
    CHECK_EQ(rig.value("电量"), "78%");
    CHECK_EQ(rig.value("状态"), "使用电池");
}

TEST(settings_app_storage_without_a_card) {
    Rig rig(3950, false);
    CHECK(rig.tap("通用"));
    CHECK(rig.tap("存储空间"));
    CHECK_EQ(rig.value("存储卡"), "不可用");
    CHECK(!rig.has("音乐"));
    CHECK(!rig.has("照片"));
}

TEST(settings_app_assistant_needs_the_network) {
    Rig rig;
    svc::network::setEnabled(false);
    rig.run(1500);
    CHECK(rig.tap("语音助手"));
    CHECK_EQ(rig.value("状态"), "未联网");
    CHECK(!rig.has("解除绑定"));
    CHECK(rig.flip("语音助手"));
    CHECK(!settings::getBool(key::kAssistantEnabled));
    CHECK(!rig.has("状态"));
    CHECK(!rig.has("语音唤醒"));
}

TEST(settings_app_update_shows_the_download_and_its_failure) {
    Rig rig;
    rig.publish("v9.0.0");
    CHECK(rig.tap("通用"));
    CHECK(rig.tap("软件更新"));  // opening the screen checks
    CHECK(svc::update::snapshot().state == svc::update::State::Available);
    CHECK_EQ(rig.value("v9.0.0"), "49 KB");
    CHECK(rig.has("下载并安装"));

    // The transfer runs inside install() here, so the screen is looked at from
    // within it, as a frame drawn during the download would see it.
    bool sawDownload = false;
    rig.duringDownload = [&] {
        rig.stage.root.tickTree(hal::millis());
        sawDownload = rig.has("正在下载") && rig.has("取消") && !rig.has("下载并安装");
        CHECK_EQ(rig.value("正在下载"), "0%");
    };
    CHECK(rig.tap("下载并安装"));
    CHECK(sawDownload);
    CHECK(svc::update::snapshot().state == svc::update::State::ReadyToRestart);
    CHECK(rig.has("立即重新启动"));
    CHECK(!rig.has("下载并安装"));
    CHECK_EQ(host::otaBytesWritten(), rig.image.size());
    CHECK(!host::rebootRequested());
}

TEST(settings_app_update_failure_can_be_retried) {
    Rig rig;
    rig.publish("v9.0.0");
    CHECK(rig.tap("通用"));
    CHECK(rig.tap("软件更新"));
    std::string good = rig.image;
    rig.image[100] = 'X';  // no longer what the manifest describes
    CHECK(rig.tap("下载并安装"));
    CHECK(svc::update::snapshot().state == svc::update::State::Failed);
    CHECK(rig.has("更新失败"));
    CHECK(rig.has("v9.0.0"));
    rig.image = good;
    CHECK(rig.tap("重试"));
    CHECK(svc::update::snapshot().state == svc::update::State::ReadyToRestart);
}

TEST(settings_app_reset_applies_the_defaults_to_the_services) {
    Rig rig;
    svc::audio::setVolume(10);
    svc::network::setEnabled(false);
    settings::setInt(key::kAppearance, 1);
    rig.run(200);
    CHECK_EQ(host::volume(), 10);
    CHECK(rig.tap("通用"));
    CHECK(rig.tap("还原"));
    CHECK(rig.tap("还原所有设置"));
    CHECK_EQ(rig.modals.count(), 1u);
    CHECK_EQ(settings::getInt(key::kVolume), 10);  // not before the confirmation

    auto* alert = static_cast<ui::Alert*>(rig.modals.top());
    rig.stage.layout();
    rig.stage.tap(uitest::centre(alert->buttonRect(1)));
    rig.run(3000);
    CHECK_EQ(rig.modals.count(), 0u);
    CHECK_EQ(settings::getInt(key::kVolume), 60);
    CHECK_EQ(host::volume(), 60);
    CHECK_EQ(settings::getInt(key::kAppearance), 0);
    CHECK(svc::network::snapshot().enabled);
    CHECK(svc::network::connected());
}
