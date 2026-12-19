#include "apps/clock/timer_tab.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>

#include "apps/clock/format.h"
#include "core/datetime.h"
#include "core/l10n.h"
#include "gfx/icons.h"
#include "gfx/typography.h"
#include "svc/clock.h"
#include "svc/settings.h"
#include "sys/ui_loop.h"
#include "ui/controls/draw_util.h"

namespace app::clock {

namespace {

namespace m = ui::metrics;
namespace timer = svc::alarms::timer;
using svc::alarms::TimerState;

constexpr int kPickerTop = 8;
constexpr int kPresetsTop = 172;
constexpr int kPresetGap = 10;
constexpr int kRingTop = 10;
constexpr int kRingSize = 198;
constexpr float kRingThickness = 8;
constexpr float kPi = 3.14159265f;

constexpr float ringRadius() {
    return (kRingSize - kRingThickness) / 2.0f;
}

const char* stateName(TimerState state) {
    switch (state) {
        case TimerState::Idle: return "idle";
        case TimerState::Running: return "running";
        case TimerState::Paused: return "paused";
        case TimerState::Done: return "done";
    }
    return "";
}

}  // namespace

TimerTab::TimerTab() {
    title = L("计时器", "Timer");
    add(&picker_);
    for (ui::Button& preset : presetButtons_) add(&preset);
    add(&cancel_);
    add(&start_);
    picker_.onChange = [this](int) { syncStart(); };
    for (int i = 0; i < 3; ++i) {
        presetButtons_[i].onTap = [this, i] {
            timer::start(presets_[static_cast<size_t>(i)]);
            reload();
        };
    }
    cancel_.onTap = [this] {
        timer::cancel();
        reload();
    };
    start_.onTap = [this] {
        if (timer_.state == TimerState::Running) {
            timer::pause();
        } else if (timer_.state == TimerState::Paused) {
            timer::resume();
        } else {
            timer::start(static_cast<uint32_t>(picker_.seconds()));
        }
        reload();
    };
    reload();
    // The wheels start on the duration used last.
    picker_.setSeconds(static_cast<int>(presets_.front()));
    syncStart();
}

void TimerTab::onAppear() {
    reload();
}

bool TimerTab::setting() const {
    return timer_.state == TimerState::Idle || timer_.state == TimerState::Done;
}

void TimerTab::layout() {
    picker_.frame = {0, kPickerTop, frame.w, picker_.frame.h};
    int total = -kPresetGap;
    for (ui::Button& preset : presetButtons_) total += preset.preferredWidth() + kPresetGap;
    int x = (frame.w - total) / 2;
    for (ui::Button& preset : presetButtons_) {
        preset.frame = {x, kPresetsTop, preset.preferredWidth(), m::kButtonHeight};
        x += preset.frame.w + kPresetGap;
    }
    placeFloatButtons(cancel_, start_, screenFrame().y);
}

void TimerTab::tick(uint32_t) {
    if (svc::alarms::version() != alarmsVersion_ || svc::settings::version() != settingsVersion_) {
        reload();
    } else if (timer_.state == TimerState::Running) {
        timer_.remainingMs = svc::alarms::snapshot().timer.remainingMs;
        // Most frames would draw the same picture: a long timer moves the ring
        // by a pixel every few seconds, and the countdown changes once a second.
        Face face{timerText(timer_.remainingMs), ringPixels()};
        if (face != face_) {
            face_ = std::move(face);
            invalidate();
        }
    }
    if (timer_.state == TimerState::Running) live_.runWhileTicked(sys::kFrameMs);
}

float TimerTab::ringLeft() const {
    return std::min(1.0f, timer_.remainingMs / (timer_.durationSeconds * 1000.0f));
}

int TimerTab::ringPixels() const {
    return static_cast<int>(std::lround(ringLeft() * 2 * kPi * ringRadius()));
}

void TimerTab::draw(gfx::Canvas& c) {
    Screen::draw(c);
    if (setting()) return;

    float cx = frame.w / 2.0f, cy = kRingTop + kRingSize / 2.0f;
    float radius = ringRadius();
    // A dotted circle for the whole duration; what is left of it is ink, and
    // shrinks clockwise towards 12 o'clock.
    c.strokeCircle(cx, cy, radius + 0.5f, gfx::Paint::tone(m::kHairlineTone), 1);
    float left = ringLeft();
    if (left > 0) c.arc(cx, cy, radius, kRingThickness, 360.0f * (1 - left), 360.0f * left);

    int inner = kRingSize - 2 * static_cast<int>(kRingThickness) - 24;
    std::string text = timerText(timer_.remainingMs);
    const gfx::Font* font = &gfx::type::numeral48;
    if (font->width(text) > inner) font = &gfx::type::numeral34;
    int mid = static_cast<int>(cy);
    c.drawText(text, (frame.w - font->width(text)) / 2, mid - 6 - font->lineHeight / 2, *font);

    // Under the countdown: when it will ring, or that it is not counting.
    const gfx::Font& note = gfx::type::footnote;
    core::Rect line{0, mid + 28, frame.w, note.lineHeight};
    if (timer_.state == TimerState::Paused) {
        ui::draw::text(c, line, L("已暂停", "Paused"), note, gfx::Align::Center);
        return;
    }
    int64_t end = svc::clock::now() + (timer_.remainingMs + 999) / 1000;
    core::DateTime at = svc::clock::toLocal(end);
    std::string when = core::formatTimeOfDay(at, svc::settings::getBool(svc::settings::key::kTime24h));
    const gfx::Bitmap& bell = gfx::icon::bell_fill_12;
    int width = bell.width + 4 + note.width(when);
    int x = (frame.w - width) / 2;
    c.drawBitmap(bell, x, line.y + (line.h - bell.height) / 2);
    ui::draw::text(c, {x + bell.width + 4, line.y, width, line.h}, when, note);
}

void TimerTab::describe(sys::console::Fields& f) const {
    svc::alarms::Timer now = svc::alarms::snapshot().timer;
    f.text("timer_state", stateName(now.state));
    f.number("timer_ms", now.remainingMs);
    f.number("timer_seconds", now.durationSeconds);
    f.number("timer_picker", picker_.seconds());
    std::string presets;
    for (uint32_t preset : presets_) presets += (presets.empty() ? "" : ",") + std::to_string(preset);
    f.text("timer_presets", presets);
}

void TimerTab::reload() {
    alarmsVersion_ = svc::alarms::version();
    settingsVersion_ = svc::settings::version();
    timer_ = svc::alarms::snapshot().timer;
    std::vector<uint32_t> presets = timerPresets(timer_.presets);
    if (presets != presets_) {
        presets_ = std::move(presets);
        for (size_t i = 0; i < 3; ++i) presetButtons_[i].title = core::formatDuration(presets_[i]);
        setNeedsLayout();
    }
    picker_.hidden = !setting();
    for (ui::Button& preset : presetButtons_) preset.hidden = !setting();
    cancel_.hidden = setting();
    syncStart();
}

void TimerTab::syncStart() {
    start_.icon = timer_.state == TimerState::Running ? &gfx::icon::pause_fill_24 : &gfx::icon::play_fill_24;
    start_.enabled = !setting() || picker_.seconds() > 0;
    invalidate();
}

}  // namespace app::clock
