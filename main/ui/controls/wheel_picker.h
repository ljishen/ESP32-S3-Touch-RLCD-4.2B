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
    // Times round a wrapping wheel, counted with selected(): one more each time it passes
    // from the last item to the first, one less the other way.
    long turns() const;
    // Called when the user's gesture settles on a different item (at release, with
    // the item the wheel will come to rest on), or on the same one after a whole turn.
    std::function<void(int)> onChange;

    bool wantsTouch() const override { return true; }
    // A touch on a wheel is always the wheel's: a sheet under it must not drag.
    bool locksTouch() const override { return touched_; }
    void touch(const TouchEvent& e) override;
    void tick(uint32_t nowMs) override;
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
    bool clicks_ = false;     // the motion is the user's: items passing click
    long clickedItem_ = 0;    // the item in the band at the last tick or jump

    std::string labelAt(int index) const;
    // `velocity`: px/s of the scroll position at a release, toward later items.
    void settleOn(long item, bool animated, float velocity = 0);
    void released(long item, float velocity = 0);
};

}  // namespace ui
