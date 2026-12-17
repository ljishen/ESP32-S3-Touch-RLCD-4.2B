// The status bar over Home and apps: time, live activity pill, indicators.
#include <algorithm>

#include "core/l10n.h"
#include "gfx/icons.h"
#include "gfx/typography.h"
#include "hal/hal.h"
#include "svc/alarms.h"
#include "svc/battery.h"
#include "svc/clock.h"
#include "svc/network.h"
#include "svc/notify.h"
#include "svc/settings.h"
#include "sys/shell/parts.h"
#include "sys/shell/rules.h"
#include "ui/controls/draw_util.h"
#include "ui/metrics.h"

namespace sys::shell {

namespace {

namespace m = ui::metrics;
constexpr int kPillMaxText = 96;
constexpr int kPillIconGap = 4;

}  // namespace

StatusBar::StatusBar() : ui::View({0, 0, m::kScreenWidth, m::kStatusBarHeight}) {}

StatusBar::Model StatusBar::build(uint32_t nowMs) const {
    Model model;
    model.time = svc::clock::valid() ? svc::clock::timeText() : "--:--";

    auto activities = svc::notify::snapshot().activities;
    if (!activities.empty()) {
        const auto& activity = activities[pillIndex(activities.size(), nowMs)];
        model.pillKind = static_cast<int>(activity.kind);
        model.pillIcon = activity.icon;
        model.pillText = activity.text;
    }

    auto battery = svc::battery::snapshot();
    if (battery.valid) model.battery = battery.percent;
    model.charging = battery.charging;

    auto network = svc::network::snapshot();
    if (network.enabled) {
        model.wifi = network.state == svc::network::State::Connected ? std::clamp(network.bars, 1, 3) : 0;
    }
    model.dnd = svc::notify::quietNow();
    for (const auto& alarm : svc::alarms::snapshot().alarms) model.alarm |= alarm.enabled;
    return model;
}

void StatusBar::refresh(uint32_t nowMs) {
    Model model = build(nowMs);
    if (model != model_) {
        model_ = std::move(model);
        invalidate();
    }
    // A countdown changes every second and two activities take turns; nothing
    // else here needs a clock of its own.
    if (model_.pillKind < 0) {
        second_.stop();
    } else if (!second_.running()) {
        second_.start(1000, [this] { refresh(hal::millis()); });
    }
}

void StatusBar::tick(uint32_t nowMs) {
    uint32_t seen = svc::settings::version() + svc::battery::version() + svc::network::version() +
                    svc::alarms::version() + svc::notify::version() + svc::clock::minuteTick() * 2654435761u;
    if (seen == seen_) return;
    seen_ = seen;
    refresh(nowMs);
}

core::Rect StatusBar::pillRect() const {
    if (model_.pillKind < 0) return {};
    const gfx::Font& font = gfx::type::caption;
    int text = std::min(font.width(model_.pillText), kPillMaxText);
    bool icon = iconNamed(model_.pillIcon, 12) != nullptr;
    int width = 2 * m::kLivePillInset + text + (icon ? m::kLivePillIcon + kPillIconGap : 0);
    return {(frame.w - width) / 2, (frame.h - m::kLivePillHeight) / 2, width, m::kLivePillHeight};
}

void StatusBar::draw(gfx::Canvas& c) {
    const gfx::Font& font = gfx::type::caption;
    ui::draw::text(c, {m::kStatusBarTimeX, 0, 80, frame.h}, model_.time, font);

    if (core::Rect pill = pillRect(); !pill.empty()) {
        // Pressed, the capsule empties to an outline.
        bool pressed = press_.active();
        if (pressed) {
            c.strokeRoundRect(pill, pill.h / 2);
        } else {
            c.fillRoundRect(pill, pill.h / 2);
        }
        gfx::Paint paint = pressed ? gfx::kInk : gfx::kPaper;
        int x = pill.x + m::kLivePillInset;
        if (const gfx::Bitmap* icon = iconNamed(model_.pillIcon, 12)) {
            c.drawBitmap(*icon, x, pill.y + (pill.h - icon->height) / 2, paint);
            x += m::kLivePillIcon + kPillIconGap;
        }
        ui::draw::text(c, {x, pill.y, pill.right() - m::kLivePillInset - x, pill.h}, model_.pillText, font,
                       gfx::Align::Left, paint);
    }

    // Right to left: battery, percent, bolt, Wi-Fi, alarm, Do Not Disturb.
    int x = frame.w - m::kStatusBarRightInset;
    auto icon = [&](const gfx::Bitmap& bitmap, int gap) {
        x -= bitmap.width;
        c.drawBitmap(bitmap, x, (frame.h - bitmap.height) / 2);
        x -= gap;
    };
    if (model_.battery >= 0) {
        x -= kBatteryWidth;
        drawBattery(c, x, (frame.h - kBatteryHeight) / 2, model_.battery);
        std::string percent = std::to_string(model_.battery) + "%";
        int width = font.width(percent);
        x -= 4 + width;
        ui::draw::text(c, {x, 0, width, frame.h}, percent, font);
        x -= 2;
        if (model_.charging) icon(gfx::icon::bolt_fill_12, 0);
        x -= 6;
    }
    if (model_.wifi >= 0) {
        const gfx::Bitmap* bars[] = {&gfx::icon::wifi_slash_16, &gfx::icon::wifi_1_16, &gfx::icon::wifi_2_16,
                                     &gfx::icon::wifi_16};
        icon(*bars[model_.wifi], 6);
    }
    if (model_.alarm) icon(gfx::icon::alarm_fill_12, 6);
    if (model_.dnd) icon(gfx::icon::moon_fill_12, 6);
}

ui::View* StatusBar::hitTest(core::Point local) {
    core::Rect pill = pillRect();
    if (hidden || pill.empty()) return nullptr;
    // The whole height of the bar counts, and a little to each side.
    return core::Rect{pill.x - 8, 0, pill.w + 16, frame.h}.contains(local) ? this : nullptr;
}

void StatusBar::touch(const ui::TouchEvent& e) {
    using Phase = ui::TouchEvent::Phase;
    bool inside = bounds().inset(-8).contains(e.pos);
    if (e.phase == Phase::Down) {
        press_.press();
    } else if (e.phase == Phase::Cancel || !inside) {
        press_.cancel();
    } else if (e.phase == Phase::Up && press_.active()) {
        press_.release();
        switch (static_cast<svc::notify::Activity>(model_.pillKind)) {
            case svc::notify::Activity::Timer: openApp("clock", "timer"); break;
            case svc::notify::Activity::Music: openApp("music"); break;
            case svc::notify::Activity::Assistant: summonAssistant(); break;
            case svc::notify::Activity::Recording: break;
        }
    }
    invalidate();
}

HomeIndicator::HomeIndicator()
    : ui::View({(m::kScreenWidth - m::kHomeIndicatorWidth) / 2,
                m::kScreenHeight - m::kHomeIndicatorBottomInset - m::kHomeIndicatorHeight,
                m::kHomeIndicatorWidth, m::kHomeIndicatorHeight}) {}

core::Rect HomeIndicator::pressRect() {
    return {(m::kScreenWidth - m::kHomeIndicatorWidth) / 2 - 12, m::kScreenHeight - m::kBottomGestureZone,
            m::kHomeIndicatorWidth + 24, m::kBottomGestureZone};
}

void HomeIndicator::draw(gfx::Canvas& c) {
    // Over ink (a photo, a filled bar) an ink capsule would vanish: count what is
    // under it and draw in the other colour.
    core::Point origin = c.origin();
    int ink = 0;
    for (int y = 0; y < frame.h; ++y) {
        for (int x = 0; x < frame.w; x += 2) ink += c.get(origin.x + x, origin.y + y) ? 1 : 0;
    }
    bool onInk = ink * 2 > frame.w / 2 * frame.h;
    c.fillRoundRect(bounds(), frame.h / 2, onInk ? gfx::kPaper : gfx::kInk);
}

namespace {
constexpr int kExitHintHeight = 24;
constexpr int kExitHintGap = 6;  // above the home indicator
}  // namespace

ExitHint::ExitHint()
    : ui::View({0, m::kScreenHeight - m::kHomeIndicatorBottomInset - m::kHomeIndicatorHeight - kExitHintGap - kExitHintHeight,
                m::kScreenWidth, kExitHintHeight}) {}

void ExitHint::draw(gfx::Canvas& c) {
    std::string_view text =
        back ? L("再滑一次返回", "Swipe Again to Go Back") : L("再滑一次退出", "Swipe Again to Exit");
    const gfx::Font& font = gfx::type::caption;
    int w = font.width(text) + 2 * 12;
    core::Rect capsule{(frame.w - w) / 2, 0, w, frame.h};
    c.fillRoundRect(capsule, frame.h / 2, gfx::kPaper);
    c.strokeRoundRect(capsule, frame.h / 2);
    c.drawTextBox(capsule, text, font, gfx::Align::Center);
}

}  // namespace sys::shell
