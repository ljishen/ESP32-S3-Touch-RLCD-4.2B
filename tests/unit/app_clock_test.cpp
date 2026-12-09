// The Clock app's text and lap arithmetic, and its tabs against the alarms service.
#include <string>
#include <vector>

#include "apps/clock/clock_app.h"
#include "apps/clock/format.h"
#include "apps/clock/stopwatch_tab.h"
#include "apps/clock/timer_tab.h"
#include "core/l10n.h"
#include "hal/hal.h"
#include "platform/host/host.h"
#include "sim_run.h"
#include "svc/alarms.h"
#include "svc/audio.h"
#include "svc/clock.h"
#include "svc/notify.h"
#include "svc/settings.h"
#include "test.h"
#include "ui/nav_stack.h"
#include "ui/view.h"

namespace {

using namespace app::clock;
namespace alarms = svc::alarms;

struct English {
    English() { core::setLanguage(core::Language::English); }
    ~English() { core::setLanguage(core::Language::Chinese); }
};

void beginServices() {
    host::reset();
    core::setLanguage(core::Language::Chinese);
    svc::settings::begin();
    svc::clock::begin();
    svc::notify::begin();
    svc::audio::begin();
    alarms::begin();
}

// One frame of the UI loop for a tab: timers, tick, and whether it asked to redraw.
bool frame(ui::View& tab) {
    runFor(20);
    ui::animator::step(hal::millis());
    tab.tickTree(hal::millis());
    bool invalid = ui::screenInvalid();
    ui::clearScreenInvalid();
    return invalid;
}

int framesDrawn(ui::View& tab, int frames) {
    int drawn = 0;
    for (int i = 0; i < frames; ++i) drawn += frame(tab) ? 1 : 0;
    return drawn;
}

}  // namespace

TEST(clock_repeat_summary) {
    CHECK_EQ(repeatSummary(0), "永不");
    CHECK_EQ(repeatSummary(kEveryDay), "每天");
    CHECK_EQ(repeatSummary(kWeekdays), "工作日");
    CHECK_EQ(repeatSummary(kWeekend), "周末");
    CHECK_EQ(repeatSummary(0x01), "周一");
    CHECK_EQ(repeatSummary(0x15), "周一 周三 周五");
    CHECK_EQ(repeatSummary(0x40), "周日");
    CHECK_EQ(repeatSummary(0xFF), "每天");  // the eighth bit means nothing
    English english;
    CHECK_EQ(repeatSummary(0), "Never");
    CHECK_EQ(repeatSummary(kWeekdays), "Weekdays");
    CHECK_EQ(repeatSummary(0x42), "Tue Sun");
}

TEST(clock_time_of_day_text) {
    CHECK_EQ(timeOfDayText(7, 5, true), "07:05");
    CHECK_EQ(timeOfDayText(0, 0, true), "00:00");
    CHECK_EQ(timeOfDayText(7, 5, false), "上午 7:05");
    CHECK_EQ(timeOfDayText(0, 30, false), "上午 12:30");
    CHECK_EQ(timeOfDayText(12, 0, false), "下午 12:00");
    CHECK_EQ(timeOfDayText(23, 59, false), "下午 11:59");
    English english;
    CHECK_EQ(timeOfDayText(19, 5, false), "7:05 PM");
    CHECK_EQ(timeOfDayText(19, 5, true), "19:05");
}

TEST(clock_alarm_subtitle) {
    alarms::Alarm alarm;
    CHECK_EQ(alarmSubtitle(alarm), "闹钟");
    alarm.repeat = kWeekdays;
    CHECK_EQ(alarmSubtitle(alarm), "闹钟，工作日");
    alarm.label = "起床";
    CHECK_EQ(alarmSubtitle(alarm), "起床，工作日");
    alarm.repeat = 0;
    CHECK_EQ(alarmSubtitle(alarm), "起床");
    English english;
    alarm.label.clear();
    alarm.repeat = kEveryDay;
    CHECK_EQ(alarmSubtitle(alarm), "Alarm, Every day");
}

TEST(clock_stopwatch_text) {
    CHECK_EQ(stopwatchText(0), "00:00.00");
    CHECK_EQ(stopwatchText(9), "00:00.00");
    CHECK_EQ(stopwatchText(10), "00:00.01");
    CHECK_EQ(stopwatchText(7250), "00:07.25");
    CHECK_EQ(stopwatchText(59999), "00:59.99");
    CHECK_EQ(stopwatchText(60000), "01:00.00");
    CHECK_EQ(stopwatchText(3599990), "59:59.99");
    CHECK_EQ(stopwatchText(3600000), "1:00:00.00");
    CHECK_EQ(stopwatchText(36061230), "10:01:01.23");
}

TEST(clock_lap_stats) {
    CHECK(lapStats({}).durations.empty());
    LapStats one = lapStats({1500});
    CHECK_EQ(one.durations.size(), 1u);
    CHECK_EQ(one.durations[0], 1500u);
    CHECK_EQ(one.fastest, -1);
    CHECK_EQ(one.slowest, -1);

    LapStats three = lapStats({1500, 2500, 5500});  // 1.5 s, 1.0 s, 3.0 s
    CHECK_EQ(three.durations[1], 1000u);
    CHECK_EQ(three.durations[2], 3000u);
    CHECK_EQ(three.fastest, 1);
    CHECK_EQ(three.slowest, 2);

    LapStats equal = lapStats({1000, 2000, 3000});
    CHECK_EQ(equal.fastest, -1);
    CHECK_EQ(equal.slowest, -1);
}

TEST(clock_timer_text_rounds_up) {
    CHECK_EQ(timerText(0), "0:00");
    CHECK_EQ(timerText(1), "0:01");
    CHECK_EQ(timerText(1000), "0:01");
    CHECK_EQ(timerText(299001), "5:00");
    CHECK_EQ(timerText(3600000), "1:00:00");
}

TEST(clock_timer_presets) {
    CHECK(timerPresets({}) == (std::vector<uint32_t>{300, 600, 900}));
    CHECK(timerPresets({42}) == (std::vector<uint32_t>{42, 300, 600}));
    CHECK(timerPresets({600, 300}) == (std::vector<uint32_t>{600, 300, 900}));
    CHECK(timerPresets({1, 2, 3}) == (std::vector<uint32_t>{1, 2, 3}));
    CHECK(timerPresets({900, 600, 300}) == (std::vector<uint32_t>{900, 600, 300}));
}

TEST(clock_stopwatch_tab_draws_only_while_running) {
    beginServices();
    StopwatchTab tab;
    tab.frame = {0, 20, 400, 268};
    tab.layoutIfNeeded();
    framesDrawn(tab, 5);
    CHECK_EQ(framesDrawn(tab, 50), 0);

    alarms::stopwatch::start();
    CHECK_EQ(framesDrawn(tab, 50), 50);
    alarms::stopwatch::lap();
    CHECK_EQ(framesDrawn(tab, 50), 50);

    alarms::stopwatch::stop();
    framesDrawn(tab, 30);  // the readout finishes moving up for the first lap
    CHECK_EQ(framesDrawn(tab, 50), 0);
    alarms::stopwatch::reset();
    framesDrawn(tab, 30);
    CHECK_EQ(framesDrawn(tab, 50), 0);
}

TEST(clock_timer_tab_draws_only_while_running) {
    beginServices();
    TimerTab tab;
    tab.frame = {0, 20, 400, 268};
    tab.layoutIfNeeded();
    framesDrawn(tab, 5);
    CHECK_EQ(framesDrawn(tab, 50), 0);

    alarms::timer::start(60);
    CHECK_EQ(framesDrawn(tab, 50), 50);
    alarms::timer::pause();
    framesDrawn(tab, 5);
    CHECK_EQ(framesDrawn(tab, 50), 0);
    alarms::timer::resume();
    CHECK_EQ(framesDrawn(tab, 50), 50);
    alarms::timer::cancel();
    framesDrawn(tab, 5);
    CHECK_EQ(framesDrawn(tab, 50), 0);
}

TEST(clock_live_ticker_stops_when_the_tab_is_not_shown) {
    beginServices();
    StopwatchTab tab;
    tab.frame = {0, 20, 400, 268};
    tab.layoutIfNeeded();
    alarms::stopwatch::start();
    framesDrawn(tab, 10);
    CHECK(ui::animator::active());
    // Left for Home with the stopwatch running: nothing ticks the tab any more.
    for (int i = 0; i < 10; ++i) {
        runFor(20);
        ui::animator::step(hal::millis());
    }
    CHECK(!ui::animator::active());
    alarms::stopwatch::reset();
}

TEST(clock_routes_select_tabs) {
    beginServices();
    ui::NavStack nav(app::clock::makeRoot());
    nav.frame = {0, 0, 400, 300};
    nav.layoutIfNeeded();
    CHECK_EQ(nav.rootScreen()->title, "闹钟");
    CHECK(!nav.rootScreen()->navBarHidden);
    app::clock::openRoute(nav, "timer");
    CHECK_EQ(nav.rootScreen()->title, "计时器");
    CHECK(nav.rootScreen()->navBarHidden);  // the readout uses the bar's height
    app::clock::openRoute(nav, "stopwatch");
    CHECK_EQ(nav.rootScreen()->title, "秒表");
    app::clock::openRoute(nav, "elsewhere");
    CHECK_EQ(nav.rootScreen()->title, "秒表");
    app::clock::openRoute(nav, "alarm");
    CHECK_EQ(nav.rootScreen()->title, "闹钟");
    CHECK(!nav.rootScreen()->navBarHidden);
    CHECK_EQ(nav.depth(), 1u);
}
