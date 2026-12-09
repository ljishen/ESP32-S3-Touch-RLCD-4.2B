// Keyboard: an on-screen keyboard covering printable ASCII in three planes
// (letters, numbers, symbols), laid out for the panel's 400 px width. It reports
// keys through callbacks; TextField::attach() wires one to a field.
#pragma once

#include <functional>
#include <string>
#include <vector>

#include "ui/animation.h"
#include "ui/controls/control_metrics.h"
#include "ui/controls/ticker.h"
#include "ui/view.h"

namespace ui {

class Keyboard : public View {
public:
    enum class Plane : uint8_t { Letters, Numbers, Symbols };
    enum class Shift : uint8_t { Off, Once, Locked };

    struct Key {
        enum class Kind : uint8_t { Char, Shift, Backspace, Plane, Space, Return };
        Kind kind;
        char ch;        // Char: as on the unshifted key
        Plane to;       // Plane: the plane it switches to
        core::Rect rect;
    };

    Keyboard();

    // The return key's label says what it will do ("Join", "Search").
    std::string returnLabel;
    // A disabled return key is drawn dotted and does nothing (password too short).
    void setReturnEnabled(bool enabled);

    std::function<void(char)> onChar;  // letters with shift applied, and space
    std::function<void()> onBackspace;
    std::function<void()> onReturn;

    Plane plane() const { return plane_; }
    Shift shift() const { return shift_; }
    void setPlane(Plane plane);

    const std::vector<Key>& keys() const { return keys_; }
    // Index of the key a touch at p belongs to: the key under it, or the nearest
    // one when it lands in a gap or the margin.
    int keyAt(core::Point p) const;
    // What a Char key types now.
    char charFor(const Key& key) const;

    void layout() override;
    bool wantsTouch() const override { return true; }
    // Typing must not drag a sheet the keyboard sits in.
    bool locksTouch() const override { return touched_; }
    void touch(const TouchEvent& e) override;
    void draw(gfx::Canvas& c) override;
    void drawOverlay(gfx::Canvas& c) override;

private:
    std::vector<Key> keys_;
    Plane plane_ = Plane::Letters;
    Shift shift_ = Shift::Off;
    int active_ = -1;          // key under the finger
    uint32_t shiftTapMs_ = 0;  // for the double tap that locks caps
    bool shiftTapped_ = false;
    bool returnEnabled_ = true;
    bool touched_ = false;
    PressHighlight press_;
    Ticker repeat_;

    void build();
    void drawKey(gfx::Canvas& c, const Key& key);
    void fire(const Key& key);
};

}  // namespace ui
