// Home: the icon grid and the dock.
#include "gfx/typography.h"
#include "svc/clock.h"
#include "sys/shell/parts.h"
#include "ui/controls/control_metrics.h"
#include "ui/controls/draw_util.h"
#include "ui/metrics.h"

namespace sys {

void drawAppIcon(gfx::Canvas& c, core::Rect rect, const gfx::Bitmap& glyph) {
    c.fillSquircle(rect);
    ui::draw::bitmapCentered(c, glyph, rect, gfx::kPaper);
}

void drawAppIcon(gfx::Canvas& c, core::Rect rect, const AppInfo& app) {
    if (app.drawIcon != nullptr) {
        app.drawIcon(c, rect);
    } else {
        drawAppIcon(c, rect, *app.glyph);
    }
}

}  // namespace sys

namespace sys::shell {

namespace {

namespace m = ui::metrics;

// A checker in the icon's shape: OR-ed over a pressed icon it greys the glyph and
// leaves the paper around the squircle alone.
const gfx::Canvas& pressMask() {
    static gfx::Canvas mask(m::kAppIconSize, m::kAppIconSize);
    static bool made = false;
    if (!made) {
        made = true;
        mask.fillSquircle({0, 0, m::kAppIconSize, m::kAppIconSize}, gfx::Paint::tone(8));
    }
    return mask;
}

core::Rect dockRect() {
    return {(m::kScreenWidth - m::kDockWidth) / 2, m::kDockY, m::kDockWidth, m::kDockHeight};
}

}  // namespace

HomeView::HomeView() : ui::View({0, 0, m::kScreenWidth, m::kScreenHeight}) {}

core::Rect HomeView::iconRect(const AppInfo& app) {
    int index = 0;  // among the apps of the same kind, in registry order
    for (const AppInfo& other : apps()) {
        if (&other == &app) break;
        if (other.dock == app.dock) ++index;
    }
    int column = index % m::kHomeColumns, row = index / m::kHomeColumns;
    int y = app.dock ? m::kDockY + (m::kDockHeight - m::kAppIconSize) / 2 : m::kHomeFirstY + row * m::kHomeRowPitch;
    return {m::kHomeFirstX + column * m::kHomeColumnPitch, y, m::kAppIconSize, m::kAppIconSize};
}

void HomeView::tick(uint32_t) {
    // The live icons show the date and the time.
    if (uint32_t minute = svc::clock::minuteTick(); minute != minute_) {
        minute_ = minute;
        invalidate();
    }
}

void HomeView::draw(gfx::Canvas& c) {
    c.strokeRoundRect(dockRect(), m::kDockRadius);
    for (const AppInfo& app : apps()) {
        core::Rect icon = iconRect(app);
        drawAppIcon(c, icon, app);
        if (&app == pressed_ && press_.active()) c.drawBitmap(pressMask().asBitmap(), icon.x, icon.y);
        if (app.dock) continue;
        int slack = (m::kHomeColumnPitch - icon.w) / 2;
        c.drawTextBox({icon.x - slack, icon.bottom() + m::kAppLabelGap, m::kHomeColumnPitch, gfx::type::caption.lineHeight},
                      app.name(), gfx::type::caption, gfx::Align::Center);
    }
}

void HomeView::touch(const ui::TouchEvent& e) {
    using Phase = ui::TouchEvent::Phase;
    if (e.phase == Phase::Down) {
        pressed_ = nullptr;
        for (const AppInfo& app : apps()) {
            // The label belongs to the icon; the gaps between icons do not.
            core::Rect target = iconRect(app).inset(-6);
            if (!app.dock) target.h += m::kAppLabelGap + gfx::type::caption.lineHeight;
            if (target.contains(e.pos)) pressed_ = &app;
        }
        if (pressed_ != nullptr) press_.press();
    } else if (pressed_ == nullptr) {
        return;
    } else if (e.phase == Phase::Cancel ||
               !iconRect(*pressed_).inset(-m::kPressSlop - 6).contains(e.pos)) {
        press_.cancel();
        pressed_ = nullptr;
    } else if (e.phase == Phase::Up) {
        press_.release();
        ui::feedback(ui::Feedback::Tap);
        openApp(pressed_->id);
    }
    invalidate();
}

}  // namespace sys::shell
