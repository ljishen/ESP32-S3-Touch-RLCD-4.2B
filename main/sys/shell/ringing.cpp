// The alarm or timer that is ringing: covers every scene until it is answered.
#include "core/l10n.h"
#include "gfx/icons.h"
#include "gfx/typography.h"
#include "sys/shell/parts.h"
#include "ui/controls/draw_util.h"
#include "ui/metrics.h"

namespace sys::shell {

namespace m = ui::metrics;

RingingOverlay::RingingOverlay()
    : ui::View({0, 0, m::kScreenWidth, m::kScreenHeight}), snooze_("", ui::Button::Style::Outlined), stop_("") {
    hidden = true;
    add(&snooze_);
    add(&stop_);
    snooze_.onTap = [] { svc::alarms::snooze(); };
    stop_.onTap = [] { svc::alarms::stopRinging(); };
}

void RingingOverlay::update(const svc::alarms::Ringing& ringing) {
    ringing_ = ringing;
    hidden = !ringing.active;
    setNeedsLayout();
    invalidate();
}

void RingingOverlay::layout() {
    constexpr int kHeight = 48, kY = 212, kGap = 16;
    snooze_.hidden = !ringing_.canSnooze;
    snooze_.title = L("稍后提醒", "Snooze");
    stop_.title = L("停止", "Stop");
    if (ringing_.canSnooze) {
        int width = (frame.w - 2 * 40 - kGap) / 2;
        snooze_.frame = {40, kY, width, kHeight};
        stop_.frame = {40 + width + kGap, kY, width, kHeight};
    } else {
        stop_.frame = {frame.w / 2 - 100, kY, 200, kHeight};
    }
}

void RingingOverlay::draw(gfx::Canvas& c) {
    // Drawn as ink on paper like everything else; drawOverlay() turns the whole
    // screen over, so it comes out as paper on ink.
    c.fillRect(bounds(), gfx::kPaper);
    bool alarm = ringing_.kind == svc::alarms::RingKind::Alarm;
    const gfx::Bitmap& icon = alarm ? gfx::icon::alarm_fill_24 : gfx::icon::timer_24;
    c.drawBitmap(icon, frame.w / 2 - icon.width / 2, 34);
    std::string label = !ringing_.label.empty() ? ringing_.label : alarm ? L("闹钟", "Alarm") : L("计时器", "Timer");
    ui::draw::text(c, {m::kScreenMargin, 68, frame.w - 2 * m::kScreenMargin, 26}, label, gfx::type::title,
                   gfx::Align::Center);
    const gfx::Font& numerals = gfx::type::numeral72;
    c.drawText(ringing_.time, (frame.w - numerals.width(ringing_.time)) / 2, 118, numerals);
}

void RingingOverlay::drawOverlay(gfx::Canvas& c) {
    c.fillRect(bounds(), gfx::Paint::invert());
}

}  // namespace sys::shell
