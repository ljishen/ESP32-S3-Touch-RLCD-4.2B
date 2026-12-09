// TextField: one line of editable text with the cursor at the end. It has no
// keys of its own: attach() connects it to a Keyboard.
#pragma once

#include <functional>
#include <string>
#include <string_view>

#include "ui/controls/control_metrics.h"
#include "ui/controls/keyboard.h"
#include "ui/controls/ticker.h"
#include "ui/view.h"

namespace ui {

class TextField : public View {
public:
    TextField();

    std::string placeholder;
    // Passwords: characters are dots, except the one just typed, which shows for
    // a second so the user can check it under a finger-sized keyboard.
    bool secure = false;
    size_t maxLength = 64;   // in characters
    bool focused = true;     // shows the blinking cursor

    const std::string& text() const { return text_; }
    void setText(std::string text);  // does not call onChange
    void insert(std::string_view text);
    void backspace();
    void clear();
    void submit() {
        if (auto done = onSubmit) done(text_);
    }

    std::function<void(const std::string&)> onChange;  // edits by the user
    std::function<void(const std::string&)> onSubmit;  // the keyboard's return key

    // Routes the keyboard's keys to this field.
    void attach(Keyboard& keyboard);

    // True while the last character of a secure field is shown in clear.
    bool revealing() const { return reveal_.running(); }
    bool cursorVisible() const { return focused && cursorOn_; }

    bool wantsTouch() const override { return true; }
    void touch(const TouchEvent& e) override;
    void tick(uint32_t nowMs) override;
    void draw(gfx::Canvas& c) override;

private:
    std::string text_;
    Ticker blink_;
    Ticker reveal_;
    bool cursorOn_ = true;

    void edited();
    core::Rect clearRect() const;
};

}  // namespace ui
