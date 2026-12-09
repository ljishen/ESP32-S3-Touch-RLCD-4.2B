#include "apps/clock/clock_app.h"

#include <cstring>

#include "apps/clock/alarm_tab.h"
#include "apps/clock/stopwatch_tab.h"
#include "apps/clock/timer_tab.h"
#include "core/l10n.h"
#include "gfx/icons.h"
#include "sys/console.h"
#include "ui/controls/tab_bar.h"

namespace app::clock {

namespace {

const char* const kRoutes[] = {"alarm", "stopwatch", "timer"};  // by tab

class ClockScreen;
ClockScreen* gScreen = nullptr;  // for the console's `state`

class ClockScreen : public ui::TabScreen {
public:
    ClockScreen() {
        namespace icon = gfx::icon;
        alarm_ = addTab(L("闹钟", "Alarm"), &icon::alarm_fill_20, std::make_unique<AlarmTab>());
        stopwatch_ = addTab(L("秒表", "Stopwatch"), &icon::stopwatch_fill_20, std::make_unique<StopwatchTab>());
        timer_ = addTab(L("计时器", "Timer"), &icon::timer_20, std::make_unique<TimerTab>());
        alarm_->onBarChanged = [this] {
            if (selectedScreen() == alarm_) syncBar();
        };
        onSelect = [this](int) { fitBar(); };
        fitBar();

        gScreen = this;
        static bool hooked = false;
        if (!hooked) {
            hooked = true;
            sys::console::addStateHook([](sys::console::Fields& f) {
                if (gScreen == nullptr) return;
                f.text("clock_tab", kRoutes[gScreen->selected()]);
                gScreen->alarm_->describe(f);
                gScreen->stopwatch_->describe(f);
                gScreen->timer_->describe(f);
            });
        }
    }
    ~ClockScreen() override {
        if (gScreen == this) gScreen = nullptr;
    }

    void show(int tab) {
        select(tab);
        fitBar();
    }

private:
    AlarmTab* alarm_;
    StopwatchTab* stopwatch_;
    TimerTab* timer_;

    // Only the alarm list has a title and bar buttons; the stopwatch and the timer
    // use the bar's height for their readouts.
    void fitBar() {
        navBarHidden = selectedScreen() != alarm_;
        setNeedsLayout();
        invalidate();
    }
};

}  // namespace

std::unique_ptr<ui::Screen> makeRoot() {
    return std::make_unique<ClockScreen>();
}

void openRoute(ui::NavStack& nav, const char* route) {
    for (int tab = 0; tab < 3; ++tab) {
        if (std::strcmp(route, kRoutes[tab]) != 0) continue;
        nav.popToRoot(false);
        // The root is the screen makeRoot() returned.
        static_cast<ClockScreen*>(nav.rootScreen())->show(tab);
    }
}

std::string route(const ui::NavStack&) {
    return gScreen != nullptr ? kRoutes[gScreen->selected()] : "";
}

}  // namespace app::clock
