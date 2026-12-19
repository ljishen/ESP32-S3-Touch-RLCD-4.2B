#include "apps/clock/stopwatch_tab.h"

#include <string>

#include "core/l10n.h"
#include "gfx/icons.h"
#include "gfx/typography.h"
#include "sys/ui_loop.h"
#include "ui/controls/draw_util.h"
#include "ui/motion.h"

namespace app::clock {

namespace {

namespace m = ui::metrics;
namespace watch = svc::alarms::stopwatch;

constexpr int kReadoutTop = 14;  // with laps below
constexpr int kLapsTop = 84;
constexpr int kLapsBottomGap = 6;
constexpr int kLapRow = 30;
constexpr int kBadgePadding = 6, kBadgeHeight = 18;

}  // namespace

StopwatchTab::StopwatchTab() {
    title = L("秒表", "Stopwatch");
    add(&scroll_);
    scroll_.content().add(&laps_);
    add(&lap_);
    add(&start_);
    lap_.onTap = [this] {
        if (watch_.running) {
            watch::lap();
        } else {
            watch::reset();
        }
        reload(true);
    };
    start_.onTap = [this] {
        if (watch_.running) {
            watch::stop();
        } else {
            watch::start();
        }
        reload(true);
    };
    reload(false);
}

void StopwatchTab::onAppear() {
    reload(false);
}

void StopwatchTab::layout() {
    // The laps stop short of the tab bar and the buttons beside it.
    scroll_.frame = {0, kLapsTop, frame.w, kTabBarTop - screenFrame().y - kLapsBottomGap - kLapsTop};
    laps_.frame.w = frame.w;
    placeFloatButtons(lap_, start_, screenFrame().y);
    readoutY_.set(static_cast<float>(readoutRest()));
}

void StopwatchTab::tick(uint32_t) {
    if (svc::alarms::version() != version_) {
        reload(true);
    } else if (watch_.running) {
        watch_.elapsedMs = svc::alarms::snapshot().stopwatch.elapsedMs;
        invalidate();  // the hundredths change every frame
    }
    if (watch_.running) live_.runWhileTicked(sys::kFrameMs);
}

void StopwatchTab::draw(gfx::Canvas& c) {
    Screen::draw(c);
    std::string text = stopwatchText(watch_.elapsedMs);
    // The hours only fit in the next face down.
    const gfx::Font* font = &gfx::type::numeral72;
    if (font->width(text) > frame.w - 2 * m::kScreenMargin) font = &gfx::type::numeral48;
    int y = static_cast<int>(readoutY_.value()) + (gfx::type::numeral72.lineHeight - font->lineHeight) / 2;
    c.drawText(text, (frame.w - font->width(text)) / 2, y, *font);
}

void StopwatchTab::LapList::draw(gfx::Canvas& c) {
    const svc::alarms::Stopwatch& w = tab_.watch_;
    const LapStats& stats = tab_.stats_;
    const gfx::Font& font = gfx::type::body;
    int count = static_cast<int>(w.laps.size());
    // Row 0 is the lap in progress, then the completed ones from the latest back.
    for (int row = 0; row <= count; ++row) {
        int lap = count - row;  // index into the completed laps; `count` = in progress
        int y = row * kLapRow;
        c.hline(m::kScreenMargin, y, frame.w - 2 * m::kScreenMargin, gfx::Paint::tone(m::kHairlineTone));
        core::Rect line{m::kLargeTitleX, y, frame.w - 2 * m::kLargeTitleX, kLapRow};
        std::string name = std::string(L("计次", "Lap")) + " " + std::to_string(lap + 1);
        int x = line.x + ui::draw::text(c, line, name, font) + 8;
        if (lap == stats.fastest || lap == stats.slowest) {
            // Where iOS colours the row green or red: the fastest gets the ink.
            bool fastest = lap == stats.fastest;
            const char* mark = fastest ? L("最快", "Best") : L("最慢", "Worst");
            int width = gfx::type::caption.width(mark) + 2 * kBadgePadding;
            core::Rect badge{x, y + (kLapRow - kBadgeHeight) / 2, width, kBadgeHeight};
            if (fastest) {
                c.fillRoundRect(badge, kBadgeHeight / 2);
            } else {
                c.strokeRoundRect(badge, kBadgeHeight / 2);
            }
            ui::draw::text(c, badge, mark, gfx::type::caption, gfx::Align::Center,
                           fastest ? gfx::kPaper : gfx::kInk);
        }
        uint32_t duration = lap == count ? w.elapsedMs - (count > 0 ? w.laps.back() : 0)
                                         : stats.durations[static_cast<size_t>(lap)];
        std::string time = stopwatchText(duration);
        drawTabular(c, time, line.right(), ui::draw::opticalTop(font, time, y, kLapRow), font);
    }
    c.hline(m::kScreenMargin, frame.h - 1, frame.w - 2 * m::kScreenMargin, gfx::Paint::tone(m::kHairlineTone));
}

void StopwatchTab::describe(sys::console::Fields& f) const {
    svc::alarms::Stopwatch now = svc::alarms::snapshot().stopwatch;
    f.flag("sw_running", now.running);
    f.number("sw_ms", now.elapsedMs);
    f.number("sw_laps", static_cast<long long>(now.laps.size()));
    f.number("sw_fastest", stats_.fastest + 1);  // lap numbers; 0 = none marked
    f.number("sw_slowest", stats_.slowest + 1);
    f.text("sw_text", stopwatchText(watch_.elapsedMs));
}

int StopwatchTab::readoutRest() const {
    if (!watch_.laps.empty()) return kReadoutTop;
    return (kTabBarTop - screenFrame().y - gfx::type::numeral72.lineHeight) / 2;
}

void StopwatchTab::reload(bool animated) {
    version_ = svc::alarms::version();
    bool hadLaps = !watch_.laps.empty();
    watch_ = svc::alarms::snapshot().stopwatch;
    stats_ = lapStats(watch_.laps);

    bool hasLaps = !watch_.laps.empty();
    scroll_.hidden = !hasLaps;
    // One row more than there are laps (the one in progress), and the closing hairline.
    int height = hasLaps ? (static_cast<int>(watch_.laps.size()) + 1) * kLapRow + 1 : 0;
    laps_.frame.h = height;
    scroll_.setContentLength(height);
    if (hasLaps != hadLaps) {
        if (animated) {
            readoutY_.animateTo(static_cast<float>(readoutRest()), ui::motion::kPushCurve, ui::motion::kPushMs);
        } else {
            readoutY_.set(static_cast<float>(readoutRest()));
        }
    }

    // Left: Lap while running, Reset once stopped with something to reset.
    bool resets = !watch_.running && watch_.elapsedMs > 0;
    lap_.icon = resets ? &gfx::icon::arrow_counterclockwise_20 : &gfx::icon::flag_fill_20;
    lap_.enabled = resets || (watch_.running && watch_.laps.size() < svc::alarms::kMaxLaps);
    start_.icon = watch_.running ? &gfx::icon::stop_fill_24 : &gfx::icon::play_fill_24;
    invalidate();
}

}  // namespace app::clock
