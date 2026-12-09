// The Calendar app: its month model, the detail line's text, and the screen driven
// on a navigation stack without the shell (tests/ui/test_calendar.py runs it in the
// simulator, sheet included).
#include <memory>
#include <string>

#include "apps/calendar/calendar.h"
#include "apps/calendar/month_model.h"
#include "core/l10n.h"
#include "platform/host/host.h"
#include "svc/clock.h"
#include "svc/settings.h"
#include "sys/console.h"
#include "sys/runtime.h"
#include "test.h"
#include "ui/nav_stack.h"
#include "ui_controls_test_util.h"

namespace {

using app::calendar::Day;
using app::calendar::MonthModel;

constexpr int64_t kNow = 1796737260;  // 2026-12-08 21:41 in Shanghai, a Tuesday
constexpr Day kToday{2026, 12, 8};

// The `state` reply's value for a key, as written: 12, true, "2026-12-08".
std::string field(const std::string& key) {
    struct Capture : sys::console::Writer {
        std::string text;
        void line(std::string_view reply) override { text = reply; }
    } capture;
    sys::console::feed("state", capture);
    std::string mark = "\"" + key + "\":";
    size_t start = capture.text.find(mark);
    if (start == std::string::npos) return "<none>";
    start += mark.size();
    size_t end = capture.text.find(",\"", start);
    if (end == std::string::npos) end = capture.text.size() - 1;
    std::string value = capture.text.substr(start, end - start);
    if (value.size() >= 2 && value.front() == '"') value = value.substr(1, value.size() - 2);
    return value;
}

// The Calendar on a stack of its own, as the shell would hold it.
struct Rig {
    uitest::Stage stage;
    ui::NavStack nav;

    Rig() {
        host::reset();
        host::setWallClock(kNow);
        host::setRtc(kNow, true);
        svc::settings::begin();
        svc::clock::begin();
        nav.frame = stage.root.bounds();
        nav.setInsets(20, 12);
        stage.root.add(&nav);
        nav.push(app::calendar::makeRoot(), false);
        run(100);
    }

    void run(uint32_t ms) {
        for (uint32_t t = 0; t < ms; t += 20) {
            stage.rest(20);
            sys::runPending();
        }
    }
    // Centre of a day circle: seven 54 px columns from x = 11, rows from y = 64.
    void tapCell(int weeks, int row, int column) {
        stage.tap(11 + 54 * column + 27, 64 + (204 / weeks) * row + 14);
        run(600);
    }
    void swipe(int dx) {
        stage.finger.down(200, 160);
        stage.finger.move(dx, 0, 8);
        stage.finger.up();
        run(600);
    }
    std::string month() { return field("cal_year") + "-" + field("cal_month"); }
};

}  // namespace

TEST(app_calendar_grid_is_monday_first) {
    using namespace app::calendar;
    CHECK_EQ(firstColumn(2026, 12), 1);  // December 1, 2026 is a Tuesday
    CHECK_EQ(firstColumn(2026, 11), 6);  // November 1 a Sunday: the last column
    CHECK_EQ(firstColumn(2027, 2), 0);
    CHECK_EQ(weeksNeeded(2026, 12), 5);
    CHECK_EQ(weeksNeeded(2026, 11), 6);
    CHECK_EQ(weeksNeeded(2027, 2), 4);   // 28 days from a Monday
    CHECK_EQ(weeksNeeded(2028, 2), 5);   // 29 days from a Tuesday
    CHECK_EQ(daysBetween({2026, 12, 8}, {2027, 1, 1}), 24);
    CHECK_EQ(daysBetween({2026, 12, 8}, {2026, 11, 1}), -37);
    CHECK_EQ(daysBetween({2024, 2, 28}, {2024, 3, 1}), 2);

    MonthModel model(kToday);
    CHECK_EQ(model.weeks(), 5);
    CHECK_EQ(model.dayAt(0), 0);   // Monday November 30
    CHECK_EQ(model.dayAt(1), 1);
    CHECK_EQ(model.dayAt(8), 8);
    CHECK_EQ(model.dayAt(31), 31);
    CHECK_EQ(model.dayAt(32), 0);  // Friday January 1
    CHECK(model.dateAt(0) == (Day{2026, 11, 30}));
    CHECK(model.dateAt(8) == kToday);
    CHECK(model.dateAt(32) == (Day{2027, 1, 1}));
    CHECK(model.dateAt(34) == (Day{2027, 1, 3}));
}

TEST(app_calendar_model_navigation_moves_the_selection) {
    MonthModel model(kToday);
    CHECK(model.selected() == kToday);
    CHECK(!model.userPicked());

    CHECK(model.step(1));
    CHECK_EQ(model.year(), 2027);
    CHECK_EQ(model.month(), 1);
    CHECK(model.selected() == (Day{2027, 1, 1}));
    CHECK(model.userPicked());
    CHECK(model.step(-2));
    CHECK_EQ(model.year(), 2026);
    CHECK_EQ(model.month(), 11);
    CHECK(model.step(1));
    CHECK(model.selected() == kToday);  // back in today's month
    CHECK(!model.userPicked());

    model.select(22);
    CHECK(model.selected() == (Day{2026, 12, 22}));
    CHECK(model.userPicked());
    model.select(0);
    model.select(32);
    CHECK(model.selected() == (Day{2026, 12, 22}));
    model.select(8);
    CHECK(!model.userPicked());

    CHECK(model.showDay({2027, 1, 1}));
    CHECK_EQ(model.month(), 1);
    CHECK(model.selected() == (Day{2027, 1, 1}));
    CHECK(!model.showDay({2027, 2, 30}));
    CHECK(!model.showDay({2100, 1, 1}));
    CHECK(model.selected() == (Day{2027, 1, 1}));
    model.goToday();
    CHECK_EQ(model.year(), 2026);
    CHECK_EQ(model.month(), 12);
    CHECK(model.selected() == kToday);

    CHECK(model.show(2028, 7));
    CHECK(!model.show(2028, 13));
    CHECK(!model.show(1900, 12));
    CHECK_EQ(model.year(), 2028);
}

TEST(app_calendar_model_stops_at_the_ends_of_the_lunar_tables) {
    MonthModel model(kToday);
    CHECK(model.show(1901, 1));
    CHECK(!model.canStep(-1));
    CHECK(!model.step(-1));
    CHECK_EQ(model.year(), 1901);
    CHECK_EQ(model.month(), 1);
    CHECK(model.canStep(1));
    // The grid still names the days before the first month.
    CHECK(model.dateAt(0) == (Day{1900, 12, 31}));

    CHECK(model.show(2099, 12));
    CHECK(!model.canStep(1));
    CHECK(!model.step(1));
    CHECK(model.step(-1));
    CHECK_EQ(model.month(), 11);
}

TEST(app_calendar_model_follows_midnight) {
    MonthModel model({2026, 12, 31});
    model.setToday({2027, 1, 1});
    // Nothing picked: the selection and the shown month follow today.
    CHECK(model.selected() == (Day{2027, 1, 1}));
    CHECK_EQ(model.year(), 2027);
    CHECK_EQ(model.month(), 1);

    model.select(15);
    model.setToday({2027, 1, 2});
    CHECK(model.selected() == (Day{2027, 1, 15}));
    CHECK(model.today() == (Day{2027, 1, 2}));
    // The picked day becomes today: the selection follows again from there.
    model.select(3);
    model.setToday({2027, 1, 3});
    CHECK(!model.userPicked());
    model.setToday({2027, 1, 4});
    CHECK(model.selected() == (Day{2027, 1, 4}));

    // Looking at another month: it stays, with its selection.
    model.step(3);
    model.setToday({2027, 1, 5});
    CHECK_EQ(model.month(), 4);
    CHECK(model.selected() == (Day{2027, 4, 1}));
}

TEST(app_calendar_detail_text) {
    using namespace app::calendar;
    core::setLanguage(core::Language::Chinese);
    CHECK_EQ(lunarDetail({2026, 12, 8}), std::string("丙午马年 十月三十"));
    CHECK_EQ(lunarDetail({2026, 12, 22}), std::string("丙午马年 冬月十四 · 冬至"));
    CHECK_EQ(lunarDetail({2027, 2, 6}), std::string("丁未羊年 正月初一 · 春节"));
    CHECK_EQ(lunarDetail({2028, 7, 1}), std::string("戊申猴年 闰五月初九"));
    CHECK_EQ(lunarDetail({1900, 12, 31}), std::string());
    CHECK_EQ(relativeDay(kToday, kToday), std::string("今天"));
    CHECK_EQ(relativeDay(kToday, {2026, 12, 9}), std::string("明天"));
    CHECK_EQ(relativeDay(kToday, {2026, 12, 7}), std::string("昨天"));
    CHECK_EQ(relativeDay(kToday, {2027, 1, 1}), std::string("24 天后"));
    CHECK_EQ(relativeDay(kToday, {2026, 11, 1}), std::string("37 天前"));

    core::setLanguage(core::Language::English);
    CHECK_EQ(lunarDetail({2026, 12, 22}), std::string("Month 11 Day 14 · Winter Solstice · Bingwu Horse"));
    CHECK_EQ(relativeDay(kToday, kToday), std::string("Today"));
    CHECK_EQ(relativeDay(kToday, {2027, 1, 1}), std::string("in 24 days"));
    CHECK_EQ(relativeDay(kToday, {2026, 11, 1}), std::string("37 days ago"));
    core::setLanguage(core::Language::Chinese);
}

TEST(app_calendar_screen_selects_and_turns_months) {
    Rig rig;
    CHECK_EQ(rig.nav.top()->title, std::string("2026年12月"));
    CHECK_EQ(field("cal_selected"), std::string("2026-12-08"));
    CHECK_EQ(field("cal_weeks"), std::string("5"));

    rig.tapCell(5, 3, 1);
    CHECK_EQ(field("cal_selected"), std::string("2026-12-22"));
    CHECK_EQ(field("cal_detail"), std::string("丙午马年 冬月十四 · 冬至"));
    rig.tapCell(5, 4, 5);  // January 2, small in the last row
    CHECK_EQ(rig.month(), std::string("2027-1"));
    CHECK_EQ(field("cal_selected"), std::string("2027-01-02"));

    rig.swipe(-200);
    CHECK_EQ(rig.month(), std::string("2027-2"));
    CHECK_EQ(rig.nav.top()->title, std::string("2027年2月"));
    rig.swipe(200);
    rig.swipe(200);
    CHECK_EQ(rig.month(), std::string("2026-12"));
    CHECK_EQ(field("cal_selected"), std::string("2026-12-08"));
    // Under a third of the width and slow: the page falls back.
    rig.stage.drag(200, 160, -60, 0);
    rig.run(600);
    CHECK_EQ(rig.month(), std::string("2026-12"));
    CHECK_EQ(field("cal_sliding"), std::string("false"));
    // A short flick is enough.
    rig.stage.finger.down(250, 160);
    rig.stage.finger.move(-60, 0, 3);
    rig.stage.finger.up();
    CHECK_EQ(field("cal_sliding"), std::string("true"));
    rig.run(600);
    CHECK_EQ(rig.month(), std::string("2027-1"));

    rig.stage.tap(356, 36);  // Today
    rig.run(600);
    CHECK_EQ(rig.month(), std::string("2026-12"));
    CHECK_EQ(field("cal_selected"), std::string("2026-12-08"));
}

TEST(app_calendar_screen_rests_and_follows_the_date) {
    Rig rig;
    rig.run(500);
    ui::clearScreenInvalid();
    rig.run(3000);
    CHECK(!ui::screenInvalid());  // nothing changed: nothing to draw
    CHECK(!ui::animator::active());

    host::advance(3 * 60 * 60 * 1000);  // past midnight
    rig.run(100);
    CHECK(ui::screenInvalid());
    CHECK_EQ(field("cal_today"), std::string("2026-12-09"));
    CHECK_EQ(field("cal_selected"), std::string("2026-12-09"));
}

TEST(app_calendar_screen_in_english) {
    Rig rig;
    svc::settings::setString(svc::settings::key::kLanguage, "en");
    rig.run(100);
    CHECK_EQ(rig.nav.top()->title, std::string("December 2026"));
    CHECK_EQ(field("cal_detail"), std::string("Month 10 Day 30 · Bingwu Horse"));
    svc::settings::setString(svc::settings::key::kLanguage, "zh");
}
