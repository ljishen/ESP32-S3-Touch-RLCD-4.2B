// Wheel picker snapping and wrap, time and duration pickers.
#include <string>

#include "test.h"
#include "ui/controls/time_picker.h"
#include "ui/controls/wheel_picker.h"
#include "ui_controls_test_util.h"

namespace {

using uitest::Stage;
constexpr int kRow = ui::metrics::kWheelRowHeight;

struct Wheel : Stage {
    ui::WheelPicker wheel;
    int changes = 0;
    int last = -1;
    explicit Wheel(bool wraps, int count = 10) {
        wheel.frame = {100, 50, 80, 5 * kRow};
        wheel.wraps = wraps;
        wheel.setRange(count, [](int i) { return std::to_string(i); });
        wheel.onChange = [this](int i) {
            ++changes;
            last = i;
        };
        root.add(&wheel);
    }
    // Drags from the band by `rows` (positive = towards later items) and stops.
    void dragRows(float rows) {
        drag(140, 125, 0, static_cast<int>(-rows * kRow));
        settle();
    }
};

int gClicks = 0;
void countClick(ui::Feedback) { ++gClicks; }

}  // namespace

TEST(ui_controls_wheel_snaps_to_the_nearest_item) {
    Wheel w(false);
    w.dragRows(2.0f);
    CHECK_EQ(w.wheel.selected(), 2);
    w.dragRows(0.4f);  // less than half a row: back to where it was
    CHECK_EQ(w.wheel.selected(), 2);
    CHECK_EQ(w.changes, 1);
    w.dragRows(0.6f);
    CHECK_EQ(w.wheel.selected(), 3);
    w.dragRows(-1.3f);
    CHECK_EQ(w.wheel.selected(), 2);
    CHECK_EQ(w.last, 2);
    CHECK_EQ(w.changes, 3);
}

TEST(ui_controls_wheel_stops_at_its_ends_without_wrap) {
    Wheel w(false);
    w.dragRows(-3.0f);
    CHECK_EQ(w.wheel.selected(), 0);
    CHECK_EQ(w.changes, 0);
    for (int i = 0; i < 4; ++i) w.dragRows(4.0f);
    CHECK_EQ(w.wheel.selected(), 9);
    w.wheel.select(42);  // clamped
    CHECK_EQ(w.wheel.selected(), 9);
}

TEST(ui_controls_wheel_wraps_both_ways) {
    Wheel w(true);
    w.dragRows(-1.0f);
    CHECK_EQ(w.wheel.selected(), 9);
    w.dragRows(-2.0f);
    CHECK_EQ(w.wheel.selected(), 7);
    for (int i = 0; i < 3; ++i) w.dragRows(2.0f);
    CHECK_EQ(w.wheel.selected(), 3);
    // select() takes the short way round and reports nothing.
    int before = w.changes;
    w.wheel.select(8, true);
    CHECK_EQ(w.wheel.selected(), 8);
    CHECK(ui::animator::active());
    w.settle();
    CHECK_EQ(w.wheel.selected(), 8);
    CHECK_EQ(w.changes, before);
}

TEST(ui_controls_wheel_flick_coasts_and_lands_on_an_item) {
    Wheel w(true, 60);
    w.finger.down(140, 170);
    w.finger.move(0, -80, 8);  // 1000 px/s upwards
    w.finger.up();
    int target = w.wheel.selected();
    CHECK(target > 5);  // well beyond the 80 px that the finger travelled
    CHECK_EQ(w.last, target);
    CHECK(ui::animator::active());
    w.settle();
    CHECK_EQ(w.wheel.selected(), target);  // rests on the item announced at release

    // Catching the spinning wheel stops it: that touch is not a tap on a row.
    w.finger.down(140, 170);
    w.finger.move(0, -80, 8);
    w.finger.up();
    w.rest(60);
    w.finger.down(140, 170);
    w.finger.up();
    w.settle();
    CHECK(!ui::animator::active());
    int caught = w.wheel.selected();
    CHECK(caught != target);

    // A tap on a row above or below the band brings that row in.
    w.tap(140, 125 + kRow);
    w.settle();
    CHECK_EQ(w.wheel.selected(), (caught + 1) % 60);
    w.tap(140, 125 - 2 * kRow);
    w.settle();
    CHECK_EQ(w.wheel.selected(), (caught + 59) % 60);
}

TEST(ui_controls_wheel_gentle_flick_goes_at_the_fingers_pace) {
    Wheel w(false, 60);
    w.finger.down(140, 170);
    w.finger.move(0, -30, 10);  // 300 px/s: a few rows on
    w.finger.up();
    int target = w.wheel.selected();
    CHECK(target >= 3);
    // Not a jump ahead of the finger: still slowing down well after a short
    // trip's fixed time would have ended.
    w.rest(600);
    CHECK(ui::animator::active());
    w.settle();
    CHECK_EQ(w.wheel.selected(), target);
}

TEST(ui_controls_wheel_flick_past_the_end_returns_promptly) {
    // Flicked past the last item, it comes back from the rubber band promptly.
    Wheel ends(false, 2);
    ends.finger.down(140, 170);
    ends.finger.move(0, -90, 9);  // 1000 px/s, beyond the second item
    ends.finger.up();
    CHECK_EQ(ends.wheel.selected(), 1);
    ends.rest(400);
    CHECK(!ui::animator::active());
}

TEST(ui_controls_wheel_clicks_once_per_item_at_most_once_a_frame) {
    Wheel w(false, 60);
    gClicks = 0;
    ui::setFeedbackHandler(countClick);
    w.wheel.select(5, true);  // set by code: silent
    w.settle();
    CHECK_EQ(gClicks, 0);
    w.finger.down(140, 125);
    for (int i = 1; i <= 3; ++i) {
        w.finger.move(0, -kRow, 4);
        w.rest(20);
        CHECK_EQ(gClicks, i);
    }
    w.finger.move(0, -3 * kRow, 1);  // three items within one frame
    w.rest(20);
    CHECK_EQ(gClicks, 4);
    w.finger.rest(100);  // stop before lifting: no fling, no more items
    w.finger.up();
    w.settle();
    CHECK_EQ(gClicks, 4);
    CHECK_EQ(w.wheel.selected(), 11);

    // Pulled past the first item and let go: no item passes, nothing clicks.
    Wheel ends(false, 3);
    gClicks = 0;
    ends.finger.down(140, 125);
    ends.finger.move(0, 2 * kRow, 8);
    ends.rest(20);
    ends.finger.rest(100);
    ends.finger.up();
    ends.settle();
    CHECK_EQ(gClicks, 0);
    CHECK_EQ(ends.wheel.selected(), 0);
    ui::setFeedbackHandler(nullptr);
}

TEST(ui_controls_time_picker_24_and_12_hour) {
    Stage s;
    ui::TimePicker day(true), half(false);
    day.frame = half.frame = {0, 50, 400, 150};
    s.root.add(&day);
    day.setTime(23, 59);
    CHECK_EQ(day.hour(), 23);
    CHECK_EQ(day.minute(), 59);
    s.layout();
    int h = -1, m = -1;
    day.onChange = [&](int hour, int minute) {
        h = hour;
        m = minute;
    };
    core::Rect minutes = day.minuteWheel().frame;
    s.drag(minutes.midX(), 125, 0, -kRow);  // 59 wraps to 00; the hour is independent
    s.settle();
    CHECK_EQ(h, 23);
    CHECK_EQ(m, 0);

    s.root.remove(&day);
    s.root.add(&half);
    for (int hour : {0, 7, 12, 19, 23}) {
        half.setTime(hour, 5);
        CHECK_EQ(half.hour(), hour);
    }
    half.setTime(0, 5);
    CHECK_EQ(half.hourWheel().selected(), 0);  // shown as 12
    CHECK_EQ(half.periodWheel().selected(), 0);
    half.setTime(13, 5);
    CHECK_EQ(half.hourWheel().selected(), 1);
    CHECK_EQ(half.periodWheel().selected(), 1);

    // Turning the hour past 12 goes on into the other half of the day, either way.
    int hour = -1;
    half.onChange = [&](int h, int) { hour = h; };
    s.layout();
    const int x = half.hourWheel().frame.midX();
    auto turn = [&](int rows) {
        s.drag(x, 125, 0, -rows * kRow);
        s.settle();
        return hour;
    };
    half.setTime(11, 5);
    CHECK_EQ(turn(1), 12);  // 11 AM, then 12 PM
    CHECK_EQ(turn(1), 13);
    CHECK_EQ(turn(-2), 11);
    CHECK_EQ(turn(-2), 9);  // not past 12
    half.setTime(23, 5);
    CHECK_EQ(turn(1), 0);  // 11 PM, then 12 AM
    CHECK_EQ(turn(-1), 23);
    // The wheel may rest on any copy of the hour when code sets it.
    half.setTime(1, 5);
    CHECK_EQ(turn(-2), 23);
    for (int i = 0; i < 6; ++i) turn(2);  // a whole turn in steps
    CHECK_EQ(hour, 11);
}

TEST(ui_controls_duration_picker_totals_its_wheels) {
    Stage s;
    ui::DurationPicker picker;
    picker.frame = {0, 50, 400, 150};
    s.root.add(&picker);
    s.layout();
    picker.setSeconds(2 * 3600 + 5 * 60 + 9);
    CHECK_EQ(picker.wheel(0).selected(), 2);
    CHECK_EQ(picker.wheel(1).selected(), 5);
    CHECK_EQ(picker.wheel(2).selected(), 9);
    int total = -1;
    picker.onChange = [&](int seconds) { total = seconds; };
    s.drag(picker.wheel(2).frame.midX(), 125, 0, -kRow);
    s.settle();
    CHECK_EQ(total, 2 * 3600 + 5 * 60 + 10);
    CHECK_EQ(picker.seconds(), total);
}
