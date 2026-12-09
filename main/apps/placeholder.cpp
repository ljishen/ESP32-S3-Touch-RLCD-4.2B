// Stand-in root screens, so the shell is complete before the apps exist, and the
// two live icons.
#include <cmath>
#include <string>

#include "apps/registry.h"
#include "core/l10n.h"
#include "gfx/typography.h"
#include "svc/clock.h"
#include "ui/animation.h"
#include "ui/metrics.h"

namespace app {

namespace {

namespace m = ui::metrics;

class DetailScreen : public ui::Screen {
public:
    DetailScreen() { title = L("详情", "Details"); }
    void draw(gfx::Canvas& c) override {
        Screen::draw(c);
        c.drawTextBox(contentRect(), L("向右轻扫返回", "Swipe right to go back"), gfx::type::footnote,
                      gfx::Align::Center);
    }
};

class PlaceholderScreen : public ui::Screen {
public:
    explicit PlaceholderScreen(const sys::AppInfo& app) : app_(app) {
        title = app.name();
        largeTitle = true;
    }

    bool wantsTouch() const override { return true; }
    void touch(const ui::TouchEvent& e) override {
        using Phase = ui::TouchEvent::Phase;
        bool inside = buttonRect().contains(e.pos);
        if (e.phase == Phase::Down && inside) {
            press_.press();
        } else if (e.phase == Phase::Cancel || !inside) {
            press_.cancel();
        } else if (e.phase == Phase::Up && press_.active()) {
            press_.release();
            nav()->push(std::make_unique<DetailScreen>());
        }
        invalidate();
    }

    void draw(gfx::Canvas& c) override {
        Screen::draw(c);
        core::Rect area = contentRect();
        int top = area.y + largeTitleInset();
        const gfx::Bitmap& glyph = *app_.glyph;
        int y = top + (area.bottom() - top - 118) / 2;
        c.drawBitmap(glyph, area.midX() - glyph.width / 2, y);
        c.drawTextBox({area.x, y + 40, area.w, 20}, L("即将推出", "Coming Soon"), gfx::type::headline,
                      gfx::Align::Center);
        core::Rect button = buttonRect();
        bool pressed = press_.active();
        if (pressed) {
            c.fillRoundRect(button, button.h / 2);
        } else {
            c.strokeRoundRect(button, button.h / 2);
        }
        c.drawTextBox(button, L("详情", "Details"), gfx::type::headline, gfx::Align::Center,
                      pressed ? gfx::kPaper : gfx::kInk);
    }

private:
    const sys::AppInfo& app_;
    ui::PressHighlight press_;

    core::Rect buttonRect() const {
        core::Rect area = contentRect();
        int top = area.y + largeTitleInset();
        int y = top + (area.bottom() - top - 118) / 2 + 82;
        return {area.midX() - 60, y, 120, m::kButtonHeight};
    }
};

}  // namespace

std::unique_ptr<ui::Screen> makePlaceholder(int appIndex) {
    return std::make_unique<PlaceholderScreen>(sys::apps()[static_cast<size_t>(appIndex)]);
}

// Today's weekday and day number, in paper on the ink squircle like every other glyph.
void drawCalendarIcon(gfx::Canvas& c, core::Rect rect) {
    c.fillSquircle(rect);
    core::DateTime now = svc::clock::local();
    c.drawTextBox({rect.x, rect.y + 7, rect.w, 15}, core::weekdayShortName(now.weekday),
                  gfx::type::caption, gfx::Align::Center, gfx::kPaper);
    c.drawTextBox({rect.x, rect.y + 22, rect.w, 24}, std::to_string(now.day), gfx::type::title,
                  gfx::Align::Center, gfx::kPaper);
}

// A paper dial with ink hands showing the current time.
void drawClockIcon(gfx::Canvas& c, core::Rect rect) {
    c.fillSquircle(rect);
    float cx = rect.x + rect.w / 2.0f, cy = rect.y + rect.h / 2.0f;
    c.fillCircle(cx, cy, 20, gfx::kPaper);
    core::DateTime now = svc::clock::local();
    auto hand = [&](float turns, float length, float thickness) {
        float angle = turns * 6.2831853f;
        c.line(cx, cy, cx + std::sin(angle) * length, cy - std::cos(angle) * length, gfx::kInk, thickness);
    };
    hand((now.hour % 12 + now.minute / 60.0f) / 12.0f, 10, 3);
    hand(now.minute / 60.0f, 16, 2);
    c.fillCircle(cx, cy, 2.5f, gfx::kInk);
}

}  // namespace app
