// Indicators: PageDots, ProgressBar, ProgressRing, StopRing and the activity Spinner.
#pragma once

#include <string>

#include "gfx/typography.h"
#include "ui/controls/control.h"
#include "ui/controls/control_metrics.h"
#include "ui/controls/ticker.h"
#include "ui/view.h"

namespace ui {

// One dot per page, centred in the frame; the current page is solid.
class PageDots : public View {
public:
    explicit PageDots(int count = 0);
    void setCount(int count);
    void setCurrent(int current);
    int count() const { return count_; }
    int current() const { return current_; }
    void draw(gfx::Canvas& c) override;

private:
    int count_;
    int current_ = 0;
};

class ProgressBar : public View {
public:
    ProgressBar();
    float value() const { return value_; }
    void setValue(float value);  // 0..1
    void draw(gfx::Canvas& c) override;

private:
    float value_ = 0;
};

// A ring that fills clockwise from 12 o'clock, inscribed in the frame.
class ProgressRing : public View {
public:
    float thickness = 6;
    bool roundCaps = true;
    const gfx::Font* font = &gfx::type::title;

    float value() const { return value_; }
    void setValue(float value);  // 0..1
    void setText(std::string text);  // centred in the ring; empty for none
    void draw(gfx::Canvas& c) override;

private:
    float value_ = 0;
    std::string text_;
};

// A download that can be stopped: a thin ring that fills with the progress
// round a stop square, kRowButtonHeight across; onTap stops it.
class StopRing : public Control {
public:
    StopRing();
    float value() const { return value_; }
    void setValue(float value);  // 0..1
    void draw(gfx::Canvas& c) override;

private:
    float value_ = 0;
};

// Eight spokes; three are long and step round at 10 Hz. Runs while it is shown.
class Spinner : public View {
public:
    Spinner();
    int phase() const { return phase_; }
    void tick(uint32_t nowMs) override;
    void draw(gfx::Canvas& c) override;

private:
    Ticker ticker_;
    int phase_ = 0;
};

}  // namespace ui
