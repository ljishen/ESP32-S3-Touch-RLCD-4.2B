// Battery: level, charging state and low power mode.
#include <algorithm>
#include <cstdio>

#include "apps/settings/pages.h"
#include "core/l10n.h"
#include "svc/battery.h"
#include "svc/settings.h"

namespace app::settings {

namespace {

namespace battery = svc::battery;

// The cell drawn as a gauge: an outline with a terminal, filled to the level.
class Gauge : public ui::View {
public:
    explicit Gauge(int percent) : ui::View({0, 0, 34, 16}), percent_(std::clamp(percent, 0, 100)) {}
    void draw(gfx::Canvas& c) override {
        core::Rect body{0, 0, 30, 16};
        c.strokeRoundRect(body, 4, gfx::kInk);
        c.fillRoundRect({31, 5, 3, 6}, 1, gfx::kInk);
        int width = (body.w - 4) * percent_ / 100;
        if (width > 0) c.fillRoundRect({2, 2, std::max(width, 3), body.h - 4}, 2, gfx::kInk);
    }

private:
    int percent_;
};

class BatteryPage : public Page {
public:
    BatteryPage() : Page(L("电池", "Battery")) {}

    uint32_t stamp() const override { return svc::settings::version() + battery::version(); }

    void build(ui::ListBuilder& b) override {
        auto data = battery::snapshot();
        b.section();
        if (!data.valid) {
            b.row({.title = L("电量", "Level"), .value = L("无法读取", "Unavailable")});
        } else {
            b.row({.title = L("电量", "Level"),
                   .value = std::to_string(data.percent) + "%",
                   .accessory = ui::Accessory::custom(std::make_unique<Gauge>(data.percent))});
            b.row({.title = L("状态", "Status"),
                   .value = data.full ? L("已充满", "Fully Charged")
                                      : data.charging ? L("正在充电", "Charging")
                                                      : data.low ? L("电量不足", "Low Battery") : L("使用电池", "On Battery")});
            char volts[16];
            std::snprintf(volts, sizeof volts, "%.2f V", data.millivolts / 1000.0);
            b.row({.title = L("电压", "Voltage"), .value = volts});
        }

        // Below 10 % the service forces the mode on; the switch then only records
        // what the user wants afterwards.
        bool wanted = svc::settings::getBool(svc::settings::key::kLowPower);
        b.section({}, data.low && !wanted
                          ? L("电量不足，低电量模式已自动开启。", "The battery is low: Low Power Mode is on automatically.")
                          : L("低电量模式会降低天气和网络的刷新频率，并关闭语音唤醒。",
                              "Low Power Mode refreshes weather and network less often and turns the wake word off."));
        b.row({.title = L("低电量模式", "Low Power Mode"),
               .accessory = ui::Accessory::toggle(wanted, [](bool on) {
                   svc::settings::setBool(svc::settings::key::kLowPower, on);
               })});
    }
};

}  // namespace

std::unique_ptr<ui::Screen> makeBattery() {
    return std::make_unique<BatteryPage>();
}

}  // namespace app::settings
