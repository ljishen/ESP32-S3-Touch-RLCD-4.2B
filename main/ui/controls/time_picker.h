// TimePicker (hour and minute wheels, with an AM/PM wheel in 12-hour mode) and
// DurationPicker (hours, minutes, seconds).
#pragma once

#include <functional>

#include "ui/controls/wheel_picker.h"
#include "ui/view.h"

namespace ui {

class TimePicker : public View {
public:
    // ui does not know the clock settings: the caller passes the 12/24-hour choice.
    explicit TimePicker(bool is24Hour = true);

    int hour() const;    // 0..23
    int minute() const;  // 0..59
    void setTime(int hour, int minute, bool animated = false);
    std::function<void(int hour, int minute)> onChange;

    WheelPicker& hourWheel() { return hours_; }
    WheelPicker& minuteWheel() { return minutes_; }
    WheelPicker& periodWheel() { return period_; }

    void layout() override;
    void draw(gfx::Canvas& c) override;

private:
    bool is24Hour_;
    WheelPicker hours_;
    WheelPicker minutes_;
    WheelPicker period_;
    core::Rect band_;
    long hourTurns_ = 0;  // of the hour wheel, when the period was last set

    void changed();
};

class DurationPicker : public View {
public:
    DurationPicker();

    int seconds() const;  // total
    void setSeconds(int total, bool animated = false);
    std::function<void(int totalSeconds)> onChange;

    // 0 hours, 1 minutes, 2 seconds.
    WheelPicker& wheel(int index) { return wheels_[index]; }

    void layout() override;
    void draw(gfx::Canvas& c) override;

private:
    WheelPicker wheels_[3];
    core::Rect band_;
};

}  // namespace ui
