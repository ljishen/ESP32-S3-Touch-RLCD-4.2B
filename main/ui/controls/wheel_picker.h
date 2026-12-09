// WheelPicker: the drum. A column of values that follows the finger, coasts and
// snaps to an item; the item in the middle band is the selection.
#pragma once

#include <functional>
#include <string>
#include <vector>

#include "ui/animation.h"
#include "ui/controls/control_metrics.h"
#include "ui/view.h"

namespace ui {

class WheelPicker : public View {
public:
    WheelPicker();

    void setItems(std::vector<std::string> items);
    // `count` items labelled by a function (minutes, hours) instead of stored strings.
    void setRange(int count, std::function<std::string(int)> label);
    int count() const { return count_; }

    // The list repeats endlessly in both directions (minutes).
    bool wraps = false;
    // The rounded outline around the selected row. A picker made of several wheels
    // turns it off and draws one band across them.
    bool showsBand = true;
    gfx::Align align = gfx::Align::Center;

    // The item the wheel rests on, or is on its way to.
    int selected() const;
    void select(int index, bool animated = false);  // does not call onChange
    // Called when the user's gesture settles on a different item (at release, with
    // the item the wheel will come to rest on).
    std::function<void(int)> onChange;

    bool wantsTouch() const override { return true; }
    // A touch on a wheel is always the wheel's: a sheet under it must not drag.
    bool locksTouch() const override { return touched_; }
    void touch(const TouchEvent& e) override;
    void draw(gfx::Canvas& c) override;

private:
    std::vector<std::string> items_;
    std::function<std::string(int)> label_;
    int count_ = 0;
    Animated pos_;      // scroll position in pixels: item * row height
    long target_ = 0;   // unwrapped item the wheel rests on or heads for
    float dragBase_ = 0;
    bool touched_ = false;
    bool moved_ = false;

    std::string labelAt(int index) const;
    void settleOn(long item, bool animated);
    void released(long item);
};

}  // namespace ui
