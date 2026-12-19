// The Timer tab: duration wheels and recent durations, then a ring that empties
// as the time runs out, with Cancel and Pause / Resume either side of the tab bar.
#pragma once

#include <string>

#include "apps/clock/widgets.h"
#include "svc/alarms.h"
#include "sys/console.h"
#include "ui/controls/button.h"
#include "ui/controls/ticker.h"
#include "ui/controls/time_picker.h"
#include "ui/screen.h"

namespace app::clock {

class TimerTab : public ui::Screen {
public:
    TimerTab();

    void onAppear() override;
    void layout() override;
    void tick(uint32_t nowMs) override;
    void draw(gfx::Canvas& c) override;

    void describe(sys::console::Fields& f) const;  // for the console's `state`

private:
    svc::alarms::Timer timer_;
    std::vector<uint32_t> presets_;
    uint32_t alarmsVersion_ = 0;
    uint32_t settingsVersion_ = 0;
    ui::Ticker live_;  // wakes the UI loop each frame while the timer runs
    // What the running timer shows; drawn again only when it changes.
    struct Face {
        std::string countdown;
        int ringPixels = -1;  // length of the ring left, along the circle
        bool operator==(const Face&) const = default;
    };
    Face face_;
    ui::DurationPicker picker_;
    ui::Button presetButtons_[3] = {ui::Button{"", ui::Button::Style::Outlined},
                                    ui::Button{"", ui::Button::Style::Outlined},
                                    ui::Button{"", ui::Button::Style::Outlined}};
    FloatButton cancel_{&gfx::icon::xmark_20};
    FloatButton start_{&gfx::icon::play_fill_24, true};

    // The wheels show while there is nothing to count down.
    bool setting() const;
    float ringLeft() const;  // the part of the ring still inked, 0..1
    int ringPixels() const;
    void reload();
    void syncStart();
};

}  // namespace app::clock
