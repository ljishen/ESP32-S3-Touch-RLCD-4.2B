#include "ui/controls/time_picker.h"

#include <cstdio>

#include "core/l10n.h"
#include "gfx/typography.h"
#include "ui/controls/draw_util.h"

namespace ui {

namespace {

constexpr int kWheel = metrics::kWheelWidth;
constexpr int kColon = 12;
constexpr int kUnit = 34;  // room for a unit label after a duration wheel

std::string twoDigits(int n) {
    char text[8];
    std::snprintf(text, sizeof text, "%02d", n);
    return text;
}

core::Rect bandRect(const View& v, int x, int width) {
    return {x, v.frame.h / 2 - metrics::kWheelRowHeight / 2, width, metrics::kWheelRowHeight};
}

}  // namespace

TimePicker::TimePicker(bool is24Hour) : is24Hour_(is24Hour) {
    frame.h = hours_.frame.h;
    for (WheelPicker* w : {&hours_, &minutes_, &period_}) {
        w->showsBand = false;
        w->onChange = [this](int) { changed(); };
        add(w);
    }
    hours_.wraps = minutes_.wraps = true;
    hours_.onChange = [this](int) {
        // Past 12 the other half of the day begins, as on iOS.
        const long turns = hours_.turns();
        if (!is24Hour_ && (turns - hourTurns_) % 2 != 0) period_.select(1 - period_.selected(), true);
        hourTurns_ = turns;
        changed();
    };
    if (is24Hour) {
        hours_.setRange(24, twoDigits);
    } else {
        hours_.setRange(12, [](int i) { return std::to_string(i == 0 ? 12 : i); });
    }
    minutes_.setRange(60, twoDigits);
    period_.setItems({L("上午", "AM"), L("下午", "PM")});
    period_.hidden = is24Hour;
}

int TimePicker::hour() const {
    return is24Hour_ ? hours_.selected() : hours_.selected() + 12 * period_.selected();
}

int TimePicker::minute() const {
    return minutes_.selected();
}

void TimePicker::setTime(int hour, int minute, bool animated) {
    hours_.select(is24Hour_ ? hour : hour % 12, animated);
    minutes_.select(minute, animated);
    period_.select(hour / 12, animated);
    hourTurns_ = hours_.turns();
}

void TimePicker::changed() {
    if (auto fn = onChange) fn(hour(), minute());
}

void TimePicker::layout() {
    int width = 2 * kWheel + kColon + (is24Hour_ ? 0 : kWheel);
    int x = (frame.w - width) / 2;
    band_ = bandRect(*this, x - 8, width + 16);
    for (WheelPicker* w : {&hours_, &minutes_, &period_}) w->frame.h = frame.h;
    hours_.frame.x = x;
    minutes_.frame.x = x + kWheel + kColon;
    period_.frame.x = minutes_.frame.x + kWheel;
}

void TimePicker::draw(gfx::Canvas& c) {
    c.strokeRoundRect(band_, metrics::kWheelBandRadius, gfx::kInk);
    draw::text(c, {hours_.frame.right(), band_.y, kColon, band_.h}, ":", gfx::type::title,
               gfx::Align::Center);
}

DurationPicker::DurationPicker() {
    frame.h = wheels_[0].frame.h;
    const int counts[3] = {24, 60, 60};
    for (int i = 0; i < 3; ++i) {
        WheelPicker& w = wheels_[i];
        w.showsBand = false;
        w.wraps = true;
        w.align = gfx::Align::Right;
        w.frame.w = 40;
        w.setRange(counts[i], [](int n) { return std::to_string(n); });
        w.onChange = [this](int) {
            if (auto fn = onChange) fn(seconds());
        };
        add(&w);
    }
}

int DurationPicker::seconds() const {
    return wheels_[0].selected() * 3600 + wheels_[1].selected() * 60 + wheels_[2].selected();
}

void DurationPicker::setSeconds(int total, bool animated) {
    wheels_[0].select(total / 3600 % 24, animated);
    wheels_[1].select(total / 60 % 60, animated);
    wheels_[2].select(total % 60, animated);
}

void DurationPicker::layout() {
    int column = wheels_[0].frame.w + kUnit;
    int x = (frame.w - 3 * column) / 2;
    band_ = bandRect(*this, x - 4, 3 * column + 8);
    for (int i = 0; i < 3; ++i) {
        wheels_[i].frame.x = x + i * column;
        wheels_[i].frame.h = frame.h;
    }
}

void DurationPicker::draw(gfx::Canvas& c) {
    c.strokeRoundRect(band_, metrics::kWheelBandRadius, gfx::kInk);
    const char* units[3] = {L("时", "hr"), L("分", "min"), L("秒", "sec")};
    for (int i = 0; i < 3; ++i) {
        draw::text(c, {wheels_[i].frame.right() + 2, band_.y, kUnit - 2, band_.h}, units[i],
                   gfx::type::footnote);
    }
}

}  // namespace ui
