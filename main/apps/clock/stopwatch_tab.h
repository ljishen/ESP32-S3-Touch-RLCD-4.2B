// The Stopwatch tab: the running time, Lap / Reset and Start / Stop either side
// of the tab bar, and the laps.
#pragma once

#include "apps/clock/format.h"
#include "apps/clock/widgets.h"
#include "svc/alarms.h"
#include "sys/console.h"
#include "ui/animation.h"
#include "ui/controls/ticker.h"
#include "ui/screen.h"
#include "ui/scroll_view.h"

namespace app::clock {

class StopwatchTab : public ui::Screen {
public:
    StopwatchTab();

    void onAppear() override;
    void layout() override;
    void tick(uint32_t nowMs) override;
    void draw(gfx::Canvas& c) override;

    void describe(sys::console::Fields& f) const;  // for the console's `state`

private:
    // The rows, newest first under the lap still running; drawn from the tab's state.
    class LapList : public ui::View {
    public:
        explicit LapList(const StopwatchTab& tab) : tab_(tab) {}
        void draw(gfx::Canvas& c) override;

    private:
        const StopwatchTab& tab_;
    };

    svc::alarms::Stopwatch watch_;
    LapStats stats_;
    uint32_t version_ = 0;
    // Keeps the panel in its Active mode while the stopwatch runs; each pass
    // draws (tick() invalidates), and a pass that draws keeps the loop's beat.
    ui::Ticker live_;
    ui::Animated readoutY_;  // the readout is centred until there are laps to show
    ui::ScrollView scroll_;
    LapList laps_{*this};
    FloatButton lap_{&gfx::icon::flag_fill_20};
    FloatButton start_{&gfx::icon::play_fill_24, true};

    void reload(bool animated);
    int readoutRest() const;
};

}  // namespace app::clock
