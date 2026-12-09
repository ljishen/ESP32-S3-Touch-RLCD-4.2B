// Slider: a horizontal track with a knob, value 0..1. LevelSlider: the tall
// capsule of Control Center, where the fill itself is the value.
#pragma once

#include <functional>

#include "ui/animation.h"
#include "ui/controls/control_metrics.h"
#include "ui/view.h"

namespace ui {

class Slider : public View {
public:
    Slider();

    float value() const { return value_; }
    void setValue(float value);  // clamped to 0..1; does not call onChange
    // Called while the user moves the knob.
    std::function<void(float)> onChange;

    // The value a knob centred at x (own coordinates) stands for.
    float valueAt(int x) const;

    View* hitTest(core::Point local) override;
    bool wantsTouch() const override { return true; }
    bool locksTouch() const override { return dragging_; }
    void touch(const TouchEvent& e) override;
    void draw(gfx::Canvas& c) override;

private:
    float value_ = 0;
    float dragBase_ = 0;
    bool dragging_ = false;
    bool touched_ = false;

    void change(float value);
};

class LevelSlider : public View {
public:
    explicit LevelSlider(const gfx::Bitmap* icon = nullptr);

    const gfx::Bitmap* icon;
    float value() const { return value_; }
    void setValue(float value);
    std::function<void(float)> onChange;

    bool wantsTouch() const override { return true; }
    // Any touch on it is a level drag: nothing behind may take it for a scroll.
    bool locksTouch() const override { return touched_; }
    void touch(const TouchEvent& e) override;
    void draw(gfx::Canvas& c) override;

private:
    float value_ = 0;
    float dragBase_ = 0;
    bool touched_ = false;
};

}  // namespace ui
