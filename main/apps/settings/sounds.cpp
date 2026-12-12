// Sounds (volume, touch sounds, hourly chime) and Focus (Do Not Disturb and its
// schedule).
#include <cmath>

#include "apps/settings/format.h"
#include "apps/settings/pages.h"
#include "core/datetime.h"
#include "core/l10n.h"
#include "gfx/icons.h"
#include "svc/audio.h"
#include "svc/clock.h"
#include "svc/notify.h"
#include "svc/settings.h"
#include "svc/sounds.h"
#include "sys/runtime.h"
#include "ui/controls/slider.h"

namespace app::settings {

namespace {

namespace key = svc::settings::key;
namespace m = ui::metrics;

// The volume row's content: a slider between a quiet and a loud speaker.
class VolumeBar : public ui::View {
public:
    explicit VolumeBar(int width) : ui::View({0, 0, width, m::kMinTouchTarget}) {
        slider.frame = {kIcon + kGap, 0, width - 2 * (kIcon + kGap), m::kMinTouchTarget};
        add(&slider);
    }

    ui::Slider slider;

    void draw(gfx::Canvas& c) override {
        int y = (frame.h - kIcon) / 2;
        c.drawBitmap(gfx::icon::speaker_fill_20, 0, y);
        c.drawBitmap(gfx::icon::speaker_3_fill_20, frame.w - kIcon, y);
    }

private:
    static constexpr int kIcon = 20;
    static constexpr int kGap = 8;
};

class SoundsPage : public Page {
public:
    SoundsPage() : Page(L("声音", "Sounds")) {}
    ~SoundsPage() override { sys::cancel(preview_); }

    void onDisappear() override {
        sys::cancel(preview_);
        preview_ = 0;
        Page::onDisappear();
    }

    void build(ui::ListBuilder& b) override {
        b.section(L("音量", "Volume"), L("闹钟、计时器、音乐和语音助手都使用此音量。",
                                         "Alarms, timers, music and the assistant all use this volume."));
        int width = scroll().frame.w - 2 * (m::kSectionInset + m::kRowInset);
        auto bar = std::make_unique<VolumeBar>(width);
        bar->slider.setValue(static_cast<float>(svc::audio::volume()) / 100.0f);
        bar->slider.onChange = [this](float value) { adjustVolume(static_cast<int>(std::lround(value * 100.0f))); };
        // Not the page: this may run while the page is destroyed. The reload the
        // write causes comes after the finger has lifted.
        bar->slider.onRelease = [](bool) { svc::audio::setVolume(svc::audio::volume()); };
        b.row({.accessory = ui::Accessory::custom(std::move(bar))});

        b.section({}, L("勿扰模式开启时不播放提示音。", "Sounds are silenced while Do Not Disturb is on."));
        b.row({.title = L("触摸音效", "Touch Sounds"),
               .accessory = ui::Accessory::toggle(svc::settings::getBool(key::kTouchSounds), [](bool on) {
                   svc::settings::setBool(key::kTouchSounds, on);
                   svc::sounds::play(svc::sounds::Sound::Tap);
               })});
        b.row({.title = L("整点报时", "Hourly Chime"),
               .accessory = ui::Accessory::toggle(svc::settings::getBool(key::kHourlyChime), [](bool on) {
                   svc::settings::setBool(key::kHourlyChime, on);
                   if (on) svc::sounds::play(svc::sounds::Sound::Chime);
               })});
    }

private:
    sys::TimerId preview_ = 0;

    void adjustVolume(int percent) {
        if (percent == svc::audio::volume()) return;
        svc::audio::adjustVolume(percent);
        absorb();
        // One sample of the new level once the knob has come to rest, not a
        // stutter of them while it moves.
        sys::cancel(preview_);
        preview_ = sys::after(kPreviewDelayMs, [this] {
            preview_ = 0;
            svc::sounds::play(svc::sounds::Sound::Success);
        });
    }

    static constexpr uint32_t kPreviewDelayMs = 180;
};

class FocusPage : public Page {
public:
    FocusPage() : Page(L("专注模式", "Focus")) {}

    // The footer says whether the schedule applies at this minute.
    uint32_t stamp() const override { return mixStamp(svc::settings::version(), svc::clock::minuteTick()); }

    void build(ui::ListBuilder& b) override {
        b.section({}, L("开启后不显示通知横幅，也不播放提示音。闹钟和计时器仍会响铃。",
                        "Banners and sounds are silenced. Alarms and timers still ring."));
        b.row({.title = L("勿扰模式", "Do Not Disturb"),
               .accessory = ui::Accessory::toggle(svc::settings::getBool(key::kDoNotDisturb), [](bool on) {
                   svc::settings::setBool(key::kDoNotDisturb, on);
               })});

        bool scheduled = svc::settings::getBool(key::kDndScheduled);
        int from = svc::settings::getInt(key::kDndFromMin);
        int to = svc::settings::getInt(key::kDndToMin);
        b.section(L("定时", "Schedule"), scheduled && svc::notify::quietNow() && !svc::settings::getBool(key::kDoNotDisturb)
                                             ? L("现在处于定时勿扰时段。", "Do Not Disturb is on by schedule now.")
                                             : "");
        b.row({.title = L("定时开启", "Scheduled"),
               .accessory = ui::Accessory::toggle(scheduled, [](bool on) {
                   svc::settings::setBool(key::kDndScheduled, on);
               })});
        if (!scheduled) return;
        b.row({.title = L("开始", "From"),
               .value = core::formatTimeOfDay(from, use24h()),
               .accessory = ui::Accessory::chevron(),
               .onTap = [from] {
                   presentTimeSheet(L("开始时间", "From"), from,
                                    [](int minutes) { svc::settings::setInt(key::kDndFromMin, minutes); });
               }});
        b.row({.title = L("结束", "To"),
               .value = periodEndText(from, to, use24h()),
               .accessory = ui::Accessory::chevron(),
               .onTap = [to] {
                   presentTimeSheet(L("结束时间", "To"), to,
                                    [](int minutes) { svc::settings::setInt(key::kDndToMin, minutes); });
               }});
    }
};

}  // namespace

std::unique_ptr<ui::Screen> makeSounds() {
    return std::make_unique<SoundsPage>();
}

std::unique_ptr<ui::Screen> makeFocus() {
    return std::make_unique<FocusPage>();
}

}  // namespace app::settings
