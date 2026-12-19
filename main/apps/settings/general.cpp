// General: About, Software Update, Date & Time, Language & Region, Storage, Reset.
#include <algorithm>
#include <cstdio>
#include <memory>

#include "apps/settings/format.h"
#include "apps/settings/pages.h"
#include "core/l10n.h"
#include "gfx/logo.h"
#include "hal/device.h"
#include "hal/storage.h"
#include "svc/audio.h"
#include "svc/clock.h"
#include "svc/network.h"
#include "svc/photos.h"
#include "svc/settings.h"
#include "svc/update.h"
#include "svc/weather.h"
#include "sys/runtime.h"
#include "ui/controls/alert.h"
#include "ui/controls/progress.h"

namespace app::settings {

namespace {

namespace key = svc::settings::key;
namespace update = svc::update;
namespace m = ui::metrics;

// --- About ----------------------------------------------------------------------

struct Licence {
    const char* name;
    const char* terms;
};
// THIRD_PARTY_NOTICES.md in brief: the same components, in the same order.
constexpr Licence kLicences[] = {
    {"ESP-IDF", "Espressif Systems · Apache 2.0"},
    {"esp_codec_dev", "Espressif Systems · Apache 2.0"},
    {"esp_audio_codec", "Espressif Systems · Espressif Modified MIT"},
    {"esp_audio_effects", "Espressif Systems · Espressif Modified MIT"},
    {"ESP-SR", "Espressif Systems · Espressif MIT"},
    {"Open-Meteo", "open-meteo.com · CC BY 4.0"},
    {"AMap (高德地图)", "lbs.amap.com · AMap open platform terms"},
    {"Inter", "The Inter Project Authors · SIL OFL 1.1"},
    {"Noto Sans CJK SC", "Adobe · SIL OFL 1.1"},
    {"Framework7 Icons", "Vladimir Kharlampidi · MIT"},
};

class LicencesPage : public Page {
public:
    LicencesPage() : Page(L("开源许可", "Licences")) {}
    void build(ui::ListBuilder& b) override {
        b.section({}, L("完整声明见源代码中的 THIRD_PARTY_NOTICES.md。",
                        "Full notices: THIRD_PARTY_NOTICES.md in the source code."));
        for (const Licence& licence : kLicences) b.row({.title = licence.name, .subtitle = licence.terms});
        b.row({.title = L("内置图片", "Built-in Pictures"),
               .subtitle = L("公有领域作品 · Wikimedia Commons", "Public domain · Wikimedia Commons")});
        b.row({.title = "stb_image", .subtitle = "Sean Barrett · MIT / Unlicense"});
        b.row({.title = "TJpgDec", .subtitle = "ChaN · free software"});
        b.row({.title = "WAMR", .subtitle = "Intel · Apache 2.0 with LLVM exception"});
        b.row({.title = "micro-ecc", .subtitle = "Kenneth MacKay · BSD 2-Clause"});
    }
};

class LogoHeader : public ui::View {
public:
    static int height() { return gfx::kLogo.height + 2 * m::kSectionGap; }
    void draw(gfx::Canvas& c) override { c.drawBitmap(gfx::kLogo, (frame.w - gfx::kLogo.width) / 2, m::kSectionGap); }
};

class AboutPage : public Page {
public:
    AboutPage() : Page(L("关于本机", "About")) {
        list().setHeader(&logo_, [](int) { return LogoHeader::height(); });
    }

    uint32_t stamp() const override { return svc::network::version(); }

    void build(ui::ListBuilder& b) override {
        auto net = svc::network::snapshot();
        bool online = net.state == svc::network::State::Connected;
        b.section();
        // The model name is longer than a value's half of the row.
        b.row({.title = L("型号", "Model"), .subtitle = hal::sys::model()});
        b.row({.title = L("软件版本", "Version"), .value = hal::sys::version()});
        b.row({.title = L("构建日期", "Build Date"), .value = hal::sys::buildDate()});
        b.section();
        b.row({.title = L("无线局域网", "Wi-Fi"), .value = online ? net.ssid : L("未连接", "Not Connected")});
        b.row({.title = L("IP 地址", "IP Address"), .value = online ? net.ip : "—"});
        b.row({.title = L("MAC 地址", "MAC Address"), .value = hal::sys::deviceId()});
        b.section();
        hal::fs::Space data{};
        if (hal::fs::space("/data", data)) {
            b.row({.title = L("内部存储", "Internal Storage"), .value = formatBytes(data.totalBytes)});
        }
        b.row(link(nullptr, L("开源许可", "Licences"), "", [] { return std::make_unique<LicencesPage>(); }));
    }
private:
    LogoHeader logo_;
};

// --- Software Update ------------------------------------------------------------

class UpdatePage : public Page {
public:
    UpdatePage() : Page(L("软件更新", "Software Update")) {}

    uint32_t stamp() const override { return update::version(); }

    void onAppear() override {
        // Opening the screen asks, as the user came to find out.
        auto state = update::snapshot().state;
        if (state == update::State::Idle || state == update::State::UpToDate) update::check();
        Page::onAppear();
    }

    void build(ui::ListBuilder& b) override {
        using update::State;
        auto data = update::snapshot();
        std::string current = std::string(L("当前版本 ", "Installed: ")) + hal::sys::version();
        switch (data.state) {
            case State::Idle:
            case State::UpToDate:
                b.section({}, current);
                if (data.state == State::UpToDate) {
                    b.row({.title = L("已是最新版本", "Up to Date"), .accessory = ui::Accessory::checkmark(true)});
                }
                b.row(action(L("检查更新", "Check for Update"), [] { update::check(); }));
                break;
            case State::Checking:
                b.section({}, current);
                b.row({.title = L("正在检查更新…", "Checking for Update…"), .accessory = ui::Accessory::spinner()});
                break;
            case State::Available:
                release(b, data, current);
                b.section();
                b.row(action(L("下载并安装", "Download and Install"), [] { update::install(); }));
                break;
            case State::Downloading: {
                release(b, data, current);
                if (data.cancelling) {
                    b.section();
                    b.row({.title = L("正在取消…", "Cancelling…"), .accessory = ui::Accessory::spinner()});
                    break;
                }
                auto bar = std::make_unique<ui::ProgressBar>();
                bar->frame.w = 120;
                bar->setValue(data.progress);
                b.section({}, data.bytesPerSecond > 0 ? formatBytes(data.bytesPerSecond) + "/s" : "");
                b.row({.title = L("正在下载", "Downloading"),
                       .value = percentText(data.progress),
                       .accessory = ui::Accessory::custom(std::move(bar))});
                b.row(action(L("取消", "Cancel"), [] { update::cancel(); }));
                break;
            }
            case State::Verifying:
                release(b, data, current);
                b.section();
                b.row({.title = L("正在验证…", "Verifying…"), .accessory = ui::Accessory::spinner()});
                break;
            case State::ReadyToRestart:
                release(b, data, current);
                b.section({}, L("更新已下载并通过验证，重新启动后生效。", "The update is downloaded and verified. It takes effect after a restart."));
                b.row(action(L("立即重新启动", "Restart Now"), [] { update::restart(); }));
                break;
            case State::Failed:
                if (data.version.empty()) {
                    b.section({}, current);
                } else {
                    release(b, data, current);
                    b.section();
                }
                // A failed check has nothing to add to its reason.
                if (data.version.empty()) {
                    b.row({.title = data.reason()});
                } else {
                    b.row({.title = L("更新失败", "Update Failed"), .subtitle = data.reason()});
                }
                b.row(action(L("重试", "Try Again"), [version = data.version] {
                    if (version.empty()) {
                        update::check();
                    } else {
                        update::install();
                    }
                }));
                break;
        }
    }

private:
    static ui::Row action(std::string title, std::function<void()> run) {
        return {.title = std::move(title), .destructive = true, .onTap = std::move(run)};
    }

    // The card describing the release on offer; its notes are the footer.
    static void release(ui::ListBuilder& b, const update::Snapshot& data, const std::string& current) {
        std::string footer = data.notes.empty() ? current : data.notes + "\n" + current;
        b.section({}, footer);
        b.row({.title = data.version,
               .subtitle = L("可用更新", "Update available"),
               .value = data.size > 0 ? formatBytes(data.size) : ""});
    }
};

// --- Date & Time ----------------------------------------------------------------

std::unique_ptr<ui::Screen> makeZoneChoices() {
    std::vector<Choice> options;
    int64_t now = svc::clock::now();
    for (const core::Zone& zone : core::zones()) {
        options.push_back({core::cityName(zone), core::offsetLabel(core::utcOffsetSeconds(zone, now))});
    }
    return makeChoices(
        L("时区", "Time Zone"), std::move(options),
        [] {
            auto zones = core::zones();
            const core::Zone& current = svc::clock::zone();
            return static_cast<int>(&current - zones.data());
        },
        [](int index) { svc::settings::setString(key::kTimeZone, core::zones()[static_cast<size_t>(index)].id); });
}

class DateTimePage : public Page {
public:
    DateTimePage() : Page(L("日期与时间", "Date & Time")) {}

    uint32_t stamp() const override {
        return mixStamp(svc::settings::version() + svc::clock::version(), svc::clock::minuteTick());
    }

    void build(ui::ListBuilder& b) override {
        bool automatic = svc::settings::getBool(key::kTimeAuto);
        auto clock = svc::clock::snapshot();
        core::DateTime now = svc::clock::local();
        const core::Zone& zone = svc::clock::zone();

        b.section();
        b.row({.title = L("24 小时制", "24-Hour Time"),
               .accessory = ui::Accessory::toggle(use24h(), [](bool on) { svc::settings::setBool(key::kTime24h, on); })});

        std::string note;
        if (automatic) {
            note = clock.syncing ? L("正在与网络时间同步…", "Synchronising with network time…")
                   : clock.lastSyncFailed ? L("无法与网络时间同步。联网后会再次尝试。",
                                              "Could not reach the time servers. It tries again once online.")
                   : clock.lastSyncUtc != 0 ? L("时间已与网络同步。", "The time is synchronised with the network.")
                                            : L("联网后自动设置时间。", "The time is set from the network once online.");
        }
        b.section({}, note);
        b.row({.title = L("自动设置", "Set Automatically"),
               .accessory = ui::Accessory::toggle(automatic, [](bool on) {
                   svc::settings::setBool(key::kTimeAuto, on);
                   if (on) svc::clock::syncFromNetwork();
               })});
        b.row(link(nullptr, L("时区", "Time Zone"),
                   std::string(core::cityName(zone)) + " " + core::offsetLabel(svc::clock::utcOffsetSeconds()),
                   makeZoneChoices));
        if (automatic) return;

        b.row({.title = L("日期", "Date"),
               .value = core::formatLongDate(now),
               .accessory = ui::Accessory::chevron(),
               .onTap = [now] {
                   presentDateSheet(L("设置日期", "Set the Date"), now, [](int year, int month, int day) {
                       core::DateTime to = svc::clock::local();
                       to.year = year;
                       to.month = month;
                       to.day = day;
                       svc::clock::setManual(to);
                   });
               }});
        b.row({.title = L("时间", "Time"),
               .value = core::formatTimeOfDay(now, use24h()),
               .accessory = ui::Accessory::chevron(),
               .onTap = [now] {
                   presentTimeSheet(L("设置时间", "Set the Time"), now.hour * 60 + now.minute, [](int minutes) {
                       core::DateTime to = svc::clock::local();
                       to.hour = minutes / 60;
                       to.minute = minutes % 60;
                       to.second = 0;
                       svc::clock::setManual(to);
                   });
               }});
    }
};

// --- Language -------------------------------------------------------------------

const ui::Screen* gLanguagePage = nullptr;

class LanguagePage : public Page {
public:
    // Both names are written in their own language, whatever the current one is.
    LanguagePage() : Page(L("语言与地区", "Language & Region")) { gLanguagePage = this; }
    ~LanguagePage() override {
        if (gLanguagePage == this) gLanguagePage = nullptr;
    }

    uint32_t stamp() const override { return svc::settings::version() + svc::clock::version(); }

    void build(ui::ListBuilder& b) override {
        bool english = core::language() == core::Language::English;
        b.section(L("语言", "Language"));
        b.row({.title = "简体中文", .accessory = ui::Accessory::checkmark(!english), .onTap = [] {
                   svc::settings::setString(key::kLanguage, "zh");
               }});
        b.row({.title = "English", .accessory = ui::Accessory::checkmark(english), .onTap = [] {
                   svc::settings::setString(key::kLanguage, "en");
               }});

        bool fahrenheit = svc::settings::getBool(key::kFahrenheit);
        b.section(L("地区", "Region"));
        b.row(link(nullptr, L("时区", "Time Zone"), core::cityName(svc::clock::zone()), makeZoneChoices));
        b.row({.title = L("24 小时制", "24-Hour Time"),
               .accessory = ui::Accessory::toggle(use24h(), [](bool on) { svc::settings::setBool(key::kTime24h, on); })});
        b.row({.title = L("使用华氏度", "Use Fahrenheit"),
               .accessory = ui::Accessory::toggle(fahrenheit, [](bool on) { svc::settings::setBool(key::kFahrenheit, on); })});
    }
};

// --- Storage --------------------------------------------------------------------

// How full a volume is, as the trailing accessory of its row.
class UsageBar : public ui::View {
public:
    explicit UsageBar(float used) : ui::View({0, 0, 72, 8}), used_(std::clamp(used, 0.0f, 1.0f)) {}
    void draw(gfx::Canvas& c) override {
        c.strokeRoundRect(bounds(), frame.h / 2, gfx::kInk);
        int width = static_cast<int>(static_cast<float>(frame.w - 4) * used_ + 0.5f);
        if (width > 0) c.fillRoundRect({2, 2, std::max(width, frame.h - 4), frame.h - 4}, (frame.h - 4) / 2, gfx::kInk);
    }

private:
    float used_;
};

std::string counted(size_t count, const char* zh, const char* en) {
    return std::to_string(count) + L(zh, en) + L("", count == 1 ? "" : "s");
}

class StoragePage : public Page {
public:
    StoragePage() : Page(L("存储空间", "Storage")), usage_(std::make_shared<Usage>()) {}

    uint32_t stamp() const override { return revision_ + svc::audio::version() + svc::photos::version(); }

    void onAppear() override {
        measure();
        Page::onAppear();
    }

    void build(ui::ListBuilder& b) override {
        b.section(L("内部存储", "Internal Storage"),
                  L("保存已安装的应用及其数据，以及室内温湿度的历史记录。",
                    "Holds installed apps and their data, and the history of indoor temperature and humidity."));
        volume(b, L("内部存储", "Internal"), usage_->dataOk, usage_->data);

        b.section(L("存储卡", "Card"), usage_->measured && !usage_->sdOk
                                           ? L("未插入存储卡。音乐放在 /music，照片放在 /photos。",
                                               "No card inserted. Music goes in /music, photos in /photos.")
                                           : "");
        volume(b, L("存储卡", "Card"), usage_->sdOk, usage_->sd);
        if (usage_->sdOk) {
            int pictures = 0;
            for (int i = 0, n = svc::photos::count(); i < n; ++i) {
                if (svc::photos::item(i).kind == svc::photos::Kind::Card) ++pictures;
            }
            const auto library = svc::audio::library();
            b.row({.title = L("音乐", "Music"),
                   .value = (library->cut ? L("超过 ", "Over ") : "") + counted(library->tracks.size(), " 首", " song")});
            b.row({.title = L("照片", "Photos"), .value = counted(static_cast<size_t>(pictures), " 张", " picture")});
        }
    }

private:
    struct Usage {
        hal::fs::Space data{};
        hal::fs::Space sd{};
        bool dataOk = false;
        bool sdOk = false;
        bool measured = false;
    };
    // Shared with the worker: counting the free clusters of a large card takes
    // seconds, and the screen may be gone when it is done.
    std::shared_ptr<Usage> usage_;
    uint32_t revision_ = 0;

    void measure() {
        auto found = std::make_shared<Usage>();
        std::weak_ptr<Usage> alive = usage_;
        sys::async(
            [found] {
                found->dataOk = hal::fs::space("/data", found->data);
                found->sdOk = hal::fs::mountSd() && hal::fs::space("/sd", found->sd);
                found->measured = true;
            },
            [this, found, alive] {
                if (alive.expired()) return;
                *usage_ = *found;
                ++revision_;
            });
    }

    void volume(ui::ListBuilder& b, const char* name, bool ok, const hal::fs::Space& space) {
        if (!usage_->measured) {
            b.row({.title = name, .accessory = ui::Accessory::spinner()});
        } else if (!ok || space.totalBytes == 0) {
            b.row({.title = name, .value = L("不可用", "Unavailable")});
        } else {
            uint64_t used = space.totalBytes - std::min(space.freeBytes, space.totalBytes);
            float fraction = static_cast<float>(static_cast<double>(used) / static_cast<double>(space.totalBytes));
            b.row({.title = std::string(L("已用 ", "Used ")) + formatBytes(used),
                   .subtitle = std::string(L("共 ", "of ")) + formatBytes(space.totalBytes) + L("，可用 ", ", free ") +
                               formatBytes(space.freeBytes),
                   .accessory = ui::Accessory::custom(std::make_unique<UsageBar>(fraction))});
        }
    }
};

// --- Reset ----------------------------------------------------------------------

class ResetPage : public Page {
public:
    ResetPage() : Page(L("还原", "Reset")) {}

    void build(ui::ListBuilder& b) override {
        b.section({}, L("所有设置恢复为默认值。已保存的网络、闹钟和语音助手的绑定会保留。",
                        "Every setting returns to its default. Known networks, alarms and the assistant's binding are kept."));
        b.row({.title = L("还原所有设置", "Reset All Settings"), .destructive = true, .onTap = [] {
                   ui::Alert::show(L("还原所有设置？", "Reset All Settings?"),
                                   L("所有设置将恢复为默认值。", "Every setting returns to its default."),
                                   {{.label = L("取消", "Cancel"), .role = ui::AlertButton::Role::Cancel},
                                    {.label = L("还原", "Reset"), .role = ui::AlertButton::Role::Destructive, .action = resetSettings}});
               }});
        b.section({}, L("抹掉设置、网络、闹钟、绑定、已安装的应用及其数据和内部存储中的记录，然后重新启动。存储卡不受影响。",
                        "Erases settings, networks, alarms, the binding, installed apps with their data and the records "
                        "in internal storage, then restarts. The card is left alone."));
        b.row({.title = L("抹掉所有内容和设置", "Erase All Content and Settings"), .destructive = true, .onTap = [] {
                   ui::Alert::show(L("抹掉所有内容？", "Erase Everything?"),
                                   L("此操作无法撤销。设备将重新启动并回到初始设置。",
                                     "This cannot be undone. The device restarts into first-time setup."),
                                   {{.label = L("取消", "Cancel"), .role = ui::AlertButton::Role::Cancel},
                                    {.label = L("抹掉", "Erase"),
                                     .role = ui::AlertButton::Role::Destructive,
                                     .action = [] { svc::settings::factoryReset(); }}});
               }});
    }

private:
    // The services that mirror a setting in their own state are told, so the
    // defaults apply now and not at the next start.
    static void resetSettings() {
        svc::settings::resetAll();
        svc::network::setEnabled(svc::settings::getBool(key::kWifiEnabled));
        svc::audio::setVolume(svc::settings::getInt(key::kVolume));
        svc::weather::useAutomatic();
        setStandBy(svc::settings::getInt(key::kStandbyPage), svc::settings::getInt(key::kStandbyFace));
        if (svc::settings::getBool(key::kTimeAuto)) svc::clock::syncFromNetwork();
    }
};

// --- General --------------------------------------------------------------------

class GeneralPage : public Page {
public:
    GeneralPage() : Page(L("通用", "General")) {}

    uint32_t stamp() const override { return svc::settings::version() + update::version(); }

    void build(ui::ListBuilder& b) override {
        auto release = update::snapshot();
        b.section();
        b.row(link(nullptr, L("关于本机", "About"), "", "about"));
        b.row(link(nullptr, L("软件更新", "Software Update"), release.available() ? release.version : "",
                   "software_update"));
        b.section();
        b.row(link(nullptr, L("日期与时间", "Date & Time"), "", "date_time"));
        b.row(link(nullptr, L("语言与地区", "Language & Region"),
                   core::language() == core::Language::English ? "English" : "简体中文", "language"));
        b.row(link(nullptr, L("存储空间", "Storage"), "", "storage"));
        b.section();
        b.row(link(nullptr, L("还原", "Reset"), "", "reset"));
    }
};

}  // namespace

std::unique_ptr<ui::Screen> makeAbout() {
    return std::make_unique<AboutPage>();
}

std::unique_ptr<ui::Screen> makeUpdate() {
    return std::make_unique<UpdatePage>();
}

std::unique_ptr<ui::Screen> makeDateTime() {
    return std::make_unique<DateTimePage>();
}

std::unique_ptr<ui::Screen> makeStorage() {
    return std::make_unique<StoragePage>();
}

std::unique_ptr<ui::Screen> makeReset() {
    return std::make_unique<ResetPage>();
}

std::unique_ptr<ui::Screen> makeLanguage() {
    return std::make_unique<LanguagePage>();
}

bool isLanguagePage(const ui::Screen* screen) {
    return screen != nullptr && screen == gLanguagePage;
}

std::unique_ptr<ui::Screen> makeGeneral() {
    return std::make_unique<GeneralPage>();
}

}  // namespace app::settings
