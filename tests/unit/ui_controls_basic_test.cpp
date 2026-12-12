// Buttons, switch, slider, stepper, segmented control, tabs, alerts, charts.
#include <string>

#include "gfx/typography.h"

#include "test.h"
#include "ui/controls/alert.h"
#include "ui/controls/button.h"
#include "ui/controls/chart.h"
#include "ui/controls/segmented_control.h"
#include "ui/controls/slider.h"
#include "ui/controls/stepper.h"
#include "ui/controls/switch.h"
#include "ui/controls/tab_bar.h"
#include "ui/scroll_view.h"
#include "ui_controls_test_util.h"

namespace {
using uitest::Stage;
using uitest::centre;
}  // namespace

TEST(ui_controls_button_fires_on_release_inside_only) {
    Stage s;
    ui::Button button("OK");
    button.frame = {100, 100, 120, 36};
    s.root.add(&button);
    int taps = 0;
    button.onTap = [&] { ++taps; };

    s.finger.down(160, 118);
    CHECK(button.pressed());
    s.finger.move(0, 80, 4);  // well outside: the press lets go
    CHECK(!button.pressed());
    s.finger.up();
    CHECK_EQ(taps, 0);

    s.finger.down(160, 118);
    s.finger.move(0, 80, 4);
    s.finger.move(0, -78, 4);  // back inside before lifting
    CHECK(button.pressed());
    s.finger.up();
    CHECK_EQ(taps, 1);
    s.settle();
    CHECK(!button.pressed());  // the highlight outlives the tap only briefly

    button.enabled = false;
    s.tap(160, 118);
    CHECK_EQ(taps, 1);
}

TEST(ui_controls_small_button_has_a_36_px_target) {
    Stage s;
    ui::IconButton button;  // 28 px
    button.frame.x = 100;
    button.frame.y = 100;
    s.root.add(&button);
    CHECK(s.root.hitTest({98, 97}) == &button);    // 3 px outside the circle's box
    CHECK(s.root.hitTest({131, 131}) == &button);
    CHECK(s.root.hitTest({94, 100}) == nullptr);
    CHECK(s.root.hitTest({133, 100}) == nullptr);
}

TEST(ui_controls_button_press_is_cancelled_by_scrolling) {
    Stage s;
    ui::ScrollView scroll;
    scroll.frame = {0, 0, 400, 300};
    scroll.setContentLength(1000);
    ui::Button button("Row");
    button.frame = {20, 100, 200, 36};
    scroll.content().add(&button);
    s.root.add(&scroll);
    s.layout();
    int taps = 0;
    button.onTap = [&] { ++taps; };

    s.finger.down(100, 118);
    CHECK(button.pressed());
    s.finger.move(0, -30, 6);
    CHECK(!button.pressed());
    CHECK(scroll.dragging());
    s.finger.up();
    CHECK_EQ(taps, 0);
}

TEST(ui_controls_switch_toggles_by_tap_and_by_drag) {
    Stage s;
    ui::Switch sw;
    sw.frame.x = 100;
    sw.frame.y = 100;
    s.root.add(&sw);
    std::string log;
    sw.onChange = [&](bool on) { log += on ? '1' : '0'; };

    s.tap(120, 112);
    CHECK(sw.on());
    CHECK(ui::animator::active());  // the knob travels
    CHECK_EQ(s.finger.dispatcher.target(), static_cast<ui::View*>(nullptr));
    s.settle();

    s.drag(130, 112, -30, 0);  // knob dragged to the off side
    CHECK(!sw.on());
    s.drag(110, 112, 9, 0);    // not past the middle: stays off, no callback
    CHECK(!sw.on());
    s.drag(110, 112, 30, 0);
    CHECK(sw.on());
    CHECK_EQ(log, std::string("101"));

    sw.setOn(false);  // programmatic changes are not reported
    CHECK_EQ(log, std::string("101"));
}

TEST(ui_controls_slider_maps_position_to_value) {
    Stage s;
    ui::Slider slider;
    slider.frame = {50, 100, 218, 36};  // 200 px of knob travel
    s.root.add(&slider);
    CHECK_EQ(slider.valueAt(9), 0.0f);
    CHECK_EQ(slider.valueAt(109), 0.5f);
    CHECK_EQ(slider.valueAt(209), 1.0f);
    CHECK_EQ(slider.valueAt(-40), 0.0f);
    CHECK_EQ(slider.valueAt(500), 1.0f);

    float reported = -1;
    slider.onChange = [&](float v) { reported = v; };
    s.tap(50 + 109, 118);  // a tap jumps there
    CHECK_EQ(slider.value(), 0.5f);
    CHECK_EQ(reported, 0.5f);
    // A drag moves the knob by the finger's travel, wherever it started.
    s.drag(70, 118, 50, 0);
    CHECK_EQ(slider.value(), 0.75f);
    s.drag(70, 118, 300, 0);
    CHECK_EQ(slider.value(), 1.0f);
    // A small wobble is neither a tap elsewhere nor a drag.
    slider.setValue(0.25f);
    s.finger.down(50 + 59, 118);
    s.finger.move(4, 0, 2);
    CHECK_EQ(slider.value(), 0.25f);
    s.finger.dispatcher.cancel();
    CHECK_EQ(slider.value(), 0.25f);
}

TEST(ui_controls_sliders_report_the_release) {
    Stage s;
    ui::Slider slider;
    slider.frame = {50, 100, 218, 36};
    ui::LevelSlider level;
    level.frame = {300, 50, 56, 200};
    s.root.add(&slider);
    s.root.add(&level);
    std::string log;
    slider.onRelease = [&](bool commit) { log += commit ? "S" : "s"; };
    level.onRelease = [&](bool commit) { log += commit ? "L" : "l"; };
    s.drag(70, 118, 50, 0);
    CHECK(!slider.held());
    s.drag(328, 150, 0, -50);
    s.finger.down(70, 118);
    CHECK(slider.held());
    s.finger.dispatcher.cancel();
    s.finger.up();
    s.finger.down(328, 150);
    s.finger.dispatcher.cancel();
    s.finger.up();
    CHECK_EQ(log, std::string("SLsl"));

    // Destroyed under the finger (a page rebuilt): still released, once.
    auto held = std::make_unique<ui::Slider>();
    held->frame = {50, 200, 218, 36};
    held->onRelease = [&](bool commit) { log += commit ? "D" : "d"; };
    s.root.add(held.get());
    s.finger.down(70, 218);
    held->removeFromParent();
    held.reset();
    s.finger.up();
    CHECK_EQ(log, std::string("SLsld"));
}

TEST(ui_controls_level_slider_follows_vertical_travel) {
    Stage s;
    ui::LevelSlider level;
    level.frame = {300, 50, 56, 200};
    level.setValue(0.5f);
    s.root.add(&level);
    s.drag(328, 150, 0, -50);
    CHECK_EQ(level.value(), 0.75f);
    s.drag(328, 150, 0, 400);
    CHECK_EQ(level.value(), 0.0f);
}

TEST(ui_controls_stepper_steps_clamps_and_repeats) {
    Stage s;
    ui::Stepper stepper;
    stepper.frame.x = 100;
    stepper.frame.y = 100;
    stepper.maximum = 20;
    s.root.add(&stepper);
    int last = -1;
    stepper.onChange = [&](int v) { last = v; };

    s.tap(100 + 63, 115);
    s.tap(100 + 63, 115);
    CHECK_EQ(stepper.value(), 2);
    s.tap(100 + 21, 115);
    CHECK_EQ(last, 1);
    s.tap(100 + 21, 115);
    s.tap(100 + 21, 115);  // already at the minimum
    CHECK_EQ(stepper.value(), 0);

    s.finger.down(100 + 63, 115);
    CHECK_EQ(stepper.value(), 1);
    s.rest(480);  // not yet a long press
    CHECK_EQ(stepper.value(), 1);
    s.rest(40 + 5 * 120);
    CHECK_EQ(stepper.value(), 7);  // one at 500 ms, then every 120 ms
    s.finger.up();
    s.rest(600);
    CHECK_EQ(stepper.value(), 7);
}

TEST(ui_controls_segmented_selects_the_touched_segment) {
    Stage s;
    ui::SegmentedControl seg({"A", "B", "C"});
    seg.frame = {50, 100, 300, 30};
    s.root.add(&seg);
    CHECK_EQ(seg.segmentAt(0), 0);
    CHECK_EQ(seg.segmentAt(99), 0);
    CHECK_EQ(seg.segmentAt(100), 1);
    CHECK_EQ(seg.segmentAt(299), 2);
    CHECK_EQ(seg.segmentAt(1000), 2);

    int changes = 0;
    seg.onChange = [&](int) { ++changes; };
    s.tap(50 + 250, 115);
    CHECK_EQ(seg.selected(), 2);
    CHECK(ui::animator::active());  // the capsule slides
    s.settle();
    s.tap(50 + 250, 115);  // the same segment again: nothing to report
    CHECK_EQ(changes, 1);
    seg.select(0);
    CHECK_EQ(changes, 1);
    seg.select(7);  // out of range: ignored
    CHECK_EQ(seg.selected(), 0);
}

namespace {
struct NamedScreen : ui::Screen {
    std::string log;
    explicit NamedScreen(const char* name) { title = name; }
    void onAppear() override { log += 'A'; }
    void onDisappear() override { log += 'D'; }
};
}  // namespace

TEST(ui_controls_tab_screen_keeps_tabs_alive_and_mirrors_the_bar) {
    Stage s;
    ui::TabScreen tabs;
    tabs.frame = s.root.bounds();
    s.root.add(&tabs);
    auto* one = tabs.addTab("One", nullptr, std::make_unique<NamedScreen>("One"));
    auto* two = tabs.addTab("Two", nullptr, std::make_unique<NamedScreen>("Two"));
    two->largeTitle = true;
    s.layout();
    tabs.onAppear();
    CHECK_EQ(tabs.title, std::string("One"));
    CHECK(!one->hidden && two->hidden);

    int picked = -1;
    tabs.onSelect = [&](int i) { picked = i; };
    core::Rect bar = tabs.tabBar().frame;
    CHECK_EQ(bar.h, ui::metrics::kTabBarHeight);
    CHECK_EQ(bar.bottom(), 300 - ui::metrics::kTabBarBottomInset);
    s.tap(bar.x + ui::metrics::kTabBarPadding + ui::metrics::kTabItemWidth * 3 / 2, bar.midY());
    CHECK_EQ(picked, 1);
    CHECK_EQ(tabs.selected(), 1);
    CHECK(one->hidden && !two->hidden);
    CHECK_EQ(tabs.title, std::string("Two"));
    CHECK(tabs.largeTitle);
    CHECK_EQ(one->log, std::string("AD"));
    CHECK_EQ(two->log, std::string("A"));
    s.settle();

    tabs.select(0);  // programmatic: no callback
    CHECK_EQ(picked, 1);
    CHECK_EQ(tabs.tabBar().selected(), 0);
    CHECK_EQ(one->log, std::string("ADA"));

    // A tab is chosen on the lift: a touch the shell takes for the home swipe
    // (it cancels the views' touch) or one that slides off the bar chooses none.
    int second = bar.x + ui::metrics::kTabBarPadding + ui::metrics::kTabItemWidth * 3 / 2;
    s.finger.down(second, bar.midY());
    CHECK_EQ(tabs.selected(), 0);
    s.finger.dispatcher.cancel();
    s.finger.up();
    s.finger.down(second, bar.midY());
    s.finger.move(0, -60, 6);
    s.finger.up();
    CHECK_EQ(tabs.selected(), 0);
    CHECK_EQ(picked, 1);
}

TEST(ui_controls_alert_buttons_run_their_action_and_dismiss) {
    Stage s;
    ui::ModalHost host;
    host.frame = s.root.bounds();
    s.root.add(&host);
    std::string log;
    using Role = ui::AlertButton::Role;
    auto show = [&] {
        return ui::Alert::show("Delete?", "This cannot be undone.",
                               {{"Cancel", Role::Cancel, [&] { log += 'c'; }},
                                {"Delete", Role::Destructive, [&] { log += 'd'; }}},
                               &host);
    };
    ui::Alert* alert = show();
    s.settle();
    CHECK_EQ(host.count(), 1u);
    // Two buttons share one row, each half of the 264 px card.
    core::Rect cancel = alert->buttonRect(0), destroy = alert->buttonRect(1);
    CHECK_EQ(cancel.y, destroy.y);
    CHECK_EQ(cancel.w + destroy.w, ui::metrics::kAlertWidth);
    CHECK_EQ(cancel.h, ui::metrics::kAlertButtonHeight);

    s.tap(10, 10);  // the backdrop does not dismiss an alert
    s.settle();
    CHECK_EQ(host.count(), 1u);
    s.tap(centre(destroy));
    s.settle();
    s.rest(40);
    CHECK_EQ(log, std::string("d"));
    CHECK_EQ(host.count(), 0u);

    alert = show();
    s.settle();
    s.finger.down(centre(alert->buttonRect(1)).x, centre(alert->buttonRect(1)).y);
    s.finger.move(-132, 0, 4);  // slide over to Cancel before lifting
    s.finger.up();
    s.settle();
    s.rest(40);
    CHECK_EQ(log, std::string("dc"));

    // Three buttons stack; none given means a single OK.
    alert = ui::Alert::show("Update", "", {{"Now"}, {"Tonight"}, {"Later", Role::Cancel}}, &host);
    s.settle();
    CHECK_EQ(alert->buttonRect(0).w, ui::metrics::kAlertWidth);
    CHECK_EQ(alert->buttonRect(2).y - alert->buttonRect(0).y, 2 * ui::metrics::kAlertButtonHeight);
    s.tap(centre(alert->buttonRect(2)));
    s.settle();
    s.rest(40);
    alert = ui::Alert::show("Done", "", {}, &host);
    s.settle();
    s.tap(centre(alert->buttonRect(0)));
    s.settle();
    s.rest(40);
    CHECK_EQ(host.count(), 0u);
}

TEST(ui_controls_action_sheet_options_cancel_and_backdrop) {
    Stage s;
    ui::ModalHost host;
    host.frame = s.root.bounds();
    s.root.add(&host);
    int picked = 0;
    auto show = [&] {
        return ui::ActionSheet::show("Photo", {{"Use", {}, [&] { picked = 1; }},
                                               {"Delete", ui::AlertButton::Role::Destructive,
                                                [&] { picked = 2; }}},
                                     &host);
    };
    ui::ActionSheet* sheet = show();
    s.settle();
    CHECK_EQ(sheet->cancelRect().bottom(), 300 - ui::metrics::kActionSheetMargin);
    s.tap(centre(sheet->optionRect(1)));
    s.settle();
    s.rest(40);
    CHECK_EQ(picked, 2);
    CHECK_EQ(host.count(), 0u);

    picked = 0;
    sheet = show();
    s.settle();
    s.tap(centre(sheet->cancelRect()));
    s.settle();
    s.rest(40);
    CHECK_EQ(host.count(), 0u);
    show();
    s.settle();
    s.tap(200, 20);  // backdrop
    s.settle();
    s.rest(40);
    CHECK_EQ(host.count(), 0u);
    CHECK_EQ(picked, 0);
}

TEST(ui_controls_line_chart_keeps_end_labels_off_the_axis) {
    const gfx::Font& font = gfx::type::caption;
    int labelH = font.lineHeight;
    auto inked = [](const gfx::Canvas& c, core::Rect r) {
        int n = 0;
        for (int y = r.y; y < r.bottom(); ++y) {
            for (int x = r.x; x < r.right(); ++x) n += c.get(x, y);
        }
        return n;
    };
    ui::LineChart chart;
    chart.frame = {0, 0, 200, 100};
    gfx::Canvas c(200, 100);
    // The geometry the chart documents: y labels in a gutter, the plot 5 px right
    // of it, one label line above the plot and two below.
    int plotX = font.width("10") + 5;
    int top = labelH, bottom = 100 - 2 * labelH - 3;

    // Minimum at the first point, maximum at the last: neither label fits centred.
    chart.setValues({0, 6, 3, 7, 10});
    chart.render(c);
    // Nothing under the first ring, where "0" would sit against the axis labels,
    // nor over the last one, where "10" would be cut by the edge.
    CHECK_EQ(inked(c, {plotX - 2, bottom + 5, 6, labelH}), 0);
    CHECK_EQ(inked(c, {196, 0, 4, top - 4}), 0);
    // They are beside the rings instead: below-right of the first, above-left of the last.
    CHECK(inked(c, {plotX + 6, bottom + 1, font.width("0"), labelH}) > 0);
    CHECK(inked(c, {196 - 6 - font.width("10"), top - labelH, font.width("10"), labelH}) > 0);

    // Away from the ends a label stays centred over its ring.
    c.clear();
    chart.setValues({5, 0, 10, 5, 5});
    chart.render(c);
    int midX = plotX + (200 - plotX - 4 - 1) / 2;
    CHECK(inked(c, {midX - 8, 0, 16, top - 3}) > 0);
}

TEST(ui_controls_tab_bar_items_grow_to_fit_the_longest_label) {
    namespace m = ui::metrics;
    Stage s;
    ui::TabBar bar;
    s.root.add(&bar);
    bar.setItems({{nullptr, "闹钟"}, {nullptr, "秒表"}, {nullptr, "计时器"}});
    CHECK_EQ(bar.itemWidth(), m::kTabItemWidth);

    // "Stopwatch" does not fit 64 px: every item widens with it, equally.
    bar.setItems({{nullptr, "Alarm"}, {nullptr, "Stopwatch"}, {nullptr, "Timer"}});
    int width = gfx::type::caption.width("Stopwatch") + 2 * m::kTabLabelInset;
    CHECK(width > m::kTabItemWidth);
    CHECK_EQ(bar.itemWidth(), width);
    CHECK_EQ(bar.preferredSize().w, 3 * width + 2 * m::kTabBarPadding);
    bar.frame = {50, 200, bar.preferredSize().w, bar.preferredSize().h};
    int picked = -1;
    bar.onSelect = [&](int index) { picked = index; };
    s.tap(50 + m::kTabBarPadding + 2 * width + 4, 220);  // just inside the third item
    CHECK_EQ(picked, 2);
    s.tap(50 + m::kTabBarPadding + 2 * width - 4, 220);  // just inside the second
    CHECK_EQ(picked, 1);

    // Within bounds: four items must still fit the screen.
    bar.setItems({{nullptr, "A label far too long for any tab"}, {nullptr, "B"}});
    CHECK_EQ(bar.itemWidth(), m::kTabItemMaxWidth);
    CHECK(4 * m::kTabItemMaxWidth + 2 * m::kTabBarPadding <= m::kScreenWidth);
}

namespace {
std::string gFeedbackLog;
void recordFeedback(ui::Feedback kind) { gFeedbackLog += kind == ui::Feedback::Toggle ? 'T' : 't'; }
}  // namespace

TEST(ui_controls_acting_controls_ask_for_feedback) {
    Stage s;
    gFeedbackLog.clear();
    ui::setFeedbackHandler(recordFeedback);
    ui::Button button("OK");
    button.frame = {20, 20, 100, 44};
    ui::Switch sw;
    sw.frame.x = 200;
    sw.frame.y = 100;
    ui::SegmentedControl segments({"A", "B"});
    segments.frame = {20, 200, 200, 32};
    for (ui::View* v : std::initializer_list<ui::View*>{&button, &sw, &segments}) s.root.add(v);
    s.layout();

    s.tap(centre(button.frame));
    s.finger.down(70, 42);  // pressed, then slid off: no tap, no click
    s.finger.move(200, 0, 5);
    s.finger.up();
    s.tap(220, 112);
    s.settle();
    s.tap(170, 216);   // the second segment
    s.tap(170, 216);   // already selected: nothing happens
    CHECK_EQ(gFeedbackLog, std::string("tTt"));
    ui::setFeedbackHandler(nullptr);
}
