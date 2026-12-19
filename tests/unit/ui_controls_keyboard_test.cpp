// Keyboard planes and hit assignment, text field editing, the text-entry modal.
#include <set>
#include <string>

#include "test.h"
#include "ui/controls/keyboard.h"
#include "ui/controls/text_entry.h"
#include "ui/controls/text_field.h"
#include "ui_controls_test_util.h"

namespace {

using uitest::Stage;
using uitest::centre;
using Kind = ui::Keyboard::Key::Kind;
using Plane = ui::Keyboard::Plane;
using Shift = ui::Keyboard::Shift;

struct Board : Stage {
    ui::Keyboard keyboard;
    std::string typed;
    int returns = 0;

    Board() {
        keyboard.frame = {0, 300 - ui::metrics::kKeyboardHeight, 400, ui::metrics::kKeyboardHeight};
        root.add(&keyboard);
        layout();
        keyboard.onChar = [this](char ch) { typed += ch; };
        keyboard.onBackspace = [this] {
            if (!typed.empty()) typed.pop_back();
        };
        keyboard.onReturn = [this] { ++returns; };
    }
    const ui::Keyboard::Key* find(Kind kind, char ch = 0) const {
        for (const auto& key : keyboard.keys()) {
            if (key.kind == kind && key.ch == ch) return &key;
        }
        return nullptr;
    }
    core::Point at(Kind kind, char ch = 0) const {
        core::Point p = centre(find(kind, ch)->rect);
        return {p.x, p.y + keyboard.frame.y};
    }
    void press(Kind kind, char ch = 0) { tap(at(kind, ch)); }
};

}  // namespace

TEST(ui_controls_keyboard_planes_cover_printable_ascii) {
    Board b;
    std::set<char> seen;
    for (Plane plane : {Plane::Letters, Plane::Numbers, Plane::Symbols}) {
        b.keyboard.setPlane(plane);
        for (const auto& key : b.keyboard.keys()) {
            if (key.kind == Kind::Space) seen.insert(' ');
            if (key.kind != Kind::Char) continue;
            seen.insert(key.ch);
            if (key.ch >= 'a' && key.ch <= 'z') seen.insert(static_cast<char>(key.ch - 32));
            // Finger-sized, and inside the keyboard.
            CHECK(key.rect.w >= 34 && key.rect.h >= 38);
            CHECK(key.rect.x >= 0 && key.rect.right() <= 400);
            CHECK(key.rect.bottom() <= ui::metrics::kKeyboardHeight);
        }
    }
    for (char ch = 0x20; ch < 0x7F; ++ch) CHECK(seen.count(ch) == 1);
    CHECK_EQ(seen.size(), 95u);
}

TEST(ui_controls_keyboard_assigns_gaps_to_the_nearest_key) {
    Board b;
    const auto& keys = b.keyboard.keys();
    core::Rect q = b.find(Kind::Char, 'q')->rect, w = b.find(Kind::Char, 'w')->rect;
    CHECK_EQ(w.x - q.right(), ui::metrics::kKeyGapX);
    CHECK_EQ(keys[b.keyboard.keyAt({q.right(), q.midY()})].ch, 'q');      // gap, nearer q
    CHECK_EQ(keys[b.keyboard.keyAt({w.x - 1, q.midY()})].ch, 'w');        // gap, nearer w
    CHECK_EQ(keys[b.keyboard.keyAt({0, 0})].ch, 'q');                     // the margin
    CHECK_EQ(keys[b.keyboard.keyAt({q.midX(), q.bottom() + 1})].ch, 'q'); // between rows
    CHECK(keys[b.keyboard.keyAt({399, ui::metrics::kKeyboardHeight - 1})].kind == Kind::Return);
    // Beside the shorter second row the nearest key is its first one.
    CHECK_EQ(keys[b.keyboard.keyAt({3, b.find(Kind::Char, 'a')->rect.midY()})].ch, 'a');
}

TEST(ui_controls_keyboard_shift_caps_lock_and_planes) {
    Board b;
    b.press(Kind::Char, 'h');
    b.press(Kind::Shift);
    CHECK(b.keyboard.shift() == Shift::Once);
    b.press(Kind::Char, 'i');
    CHECK(b.keyboard.shift() == Shift::Off);  // one-shot
    b.press(Kind::Shift);
    b.press(Kind::Shift);  // quick second tap locks
    CHECK(b.keyboard.shift() == Shift::Locked);
    b.press(Kind::Char, 'o');
    b.press(Kind::Char, 'k');
    b.press(Kind::Shift);
    CHECK(b.keyboard.shift() == Shift::Off);
    b.press(Kind::Space);
    CHECK_EQ(b.typed, std::string("hIOK "));

    // Two slow taps on shift are on and off, not caps lock.
    b.press(Kind::Shift);
    b.rest(600);
    b.press(Kind::Shift);
    CHECK(b.keyboard.shift() == Shift::Off);

    b.press(Kind::Plane);
    CHECK(b.keyboard.plane() == Plane::Numbers);
    b.press(Kind::Char, '7');
    b.press(Kind::Plane);  // on this plane the first plane key is "#+="
    CHECK(b.keyboard.plane() == Plane::Symbols);
    b.press(Kind::Char, '~');
    b.press(Kind::Char, '!');
    b.tap(b.at(Kind::Space).x - 150, b.at(Kind::Space).y);  // "ABC"
    CHECK(b.keyboard.plane() == Plane::Letters);
    CHECK_EQ(b.typed, std::string("hIOK 7~!"));

    // The plane key changes the plane on the lift, so a home swipe that starts
    // on it (the shell cancels the touch) leaves the plane as it was.
    core::Point plane = b.at(Kind::Plane);
    b.finger.down(plane.x, plane.y);
    CHECK(b.keyboard.plane() == Plane::Letters);
    b.finger.dispatcher.cancel();
    b.finger.up();
    CHECK(b.keyboard.plane() == Plane::Letters);
}

TEST(ui_controls_keyboard_types_on_release_and_follows_a_slide) {
    Board b;
    core::Point g = b.at(Kind::Char, 'g'), h = b.at(Kind::Char, 'h');
    b.finger.down(g.x, g.y);
    CHECK_EQ(b.typed, std::string());  // nothing until the finger lifts
    b.finger.move(h.x - g.x, 0, 4);
    b.finger.up();
    CHECK_EQ(b.typed, std::string("h"));
    b.finger.down(g.x, g.y);
    b.dispatcher.cancel();
    CHECK_EQ(b.typed, std::string("h"));
}

TEST(ui_controls_keyboard_backspace_repeats_and_return_can_be_disabled) {
    Board b;
    b.typed = "0123456789";
    core::Point back = b.at(Kind::Backspace);
    b.finger.down(back.x, back.y);
    CHECK_EQ(b.typed.size(), 9u);  // at once
    b.rest(380);
    CHECK_EQ(b.typed.size(), 9u);
    b.rest(40);  // 400 ms: repeating starts
    CHECK_EQ(b.typed.size(), 8u);
    b.rest(4 * 80);
    CHECK_EQ(b.typed.size(), 4u);
    b.finger.up();
    b.rest(500);
    CHECK_EQ(b.typed.size(), 4u);

    b.keyboard.setReturnEnabled(false);
    b.press(Kind::Return);
    CHECK_EQ(b.returns, 0);
    b.keyboard.setReturnEnabled(true);
    b.press(Kind::Return);
    CHECK_EQ(b.returns, 1);
}

TEST(ui_controls_text_field_edits_and_limits) {
    Stage s;
    ui::TextField field;
    field.frame = {12, 60, 376, 36};
    field.maxLength = 5;
    s.root.add(&field);
    std::string changes, submitted;
    field.onChange = [&](const std::string& t) { changes = t; };
    field.onSubmit = [&](const std::string& t) { submitted = t; };

    field.insert("ab");
    field.insert("\xE4\xB8\xAD");  // one CJK character counts as one
    CHECK_EQ(field.text(), std::string("ab\xE4\xB8\xAD"));
    field.insert("cd");
    field.insert("e");  // over the limit: refused whole
    CHECK_EQ(changes, std::string("ab\xE4\xB8\xAD" "cd"));
    field.backspace();
    field.backspace();
    field.backspace();  // removes the three bytes of the CJK character together
    CHECK_EQ(field.text(), std::string("ab"));
    field.submit();
    CHECK_EQ(submitted, std::string("ab"));

    s.tap(12 + 376 - 16, 78);  // the clear button
    CHECK_EQ(field.text(), std::string());
    CHECK_EQ(changes, std::string());
    field.backspace();  // nothing to delete, nothing to report
    field.setText("quiet");
    CHECK_EQ(changes, std::string());
}

TEST(ui_controls_text_field_cursor_blinks_at_1_hz_while_shown) {
    Stage s;
    ui::TextField field;
    field.frame = {12, 60, 376, 36};
    s.root.add(&field);
    s.rest(20);
    CHECK(field.cursorVisible());
    s.rest(500);
    CHECK(!field.cursorVisible());
    s.rest(500);
    CHECK(field.cursorVisible());
    s.rest(300);
    field.insert("a");  // typing shows the cursor and restarts the phase
    CHECK(field.cursorVisible());
    s.rest(480);
    CHECK(field.cursorVisible());
    s.rest(60);
    CHECK(!field.cursorVisible());

    // Hidden, the field stops asking for frames.
    field.hidden = true;
    s.rest(1200);
    CHECK(!ui::animator::scheduled());
    field.hidden = false;
    field.focused = false;
    s.rest(100);
    CHECK(!field.cursorVisible());
}

TEST(ui_controls_text_field_secure_shows_the_last_character_for_a_second) {
    Stage s;
    ui::TextField field;
    field.frame = {12, 60, 376, 36};
    field.secure = true;
    s.root.add(&field);
    CHECK(!field.revealing());
    field.insert("a");
    CHECK(field.revealing());
    s.rest(600);
    field.insert("b");  // each character gets its own second
    s.rest(960);
    CHECK(field.revealing());
    s.rest(60);
    CHECK(!field.revealing());
    field.insert("c");
    field.backspace();  // what remains was never the last typed: all dots
    CHECK(!field.revealing());
    CHECK_EQ(field.text(), std::string("ab"));
}

TEST(ui_controls_text_entry_returns_the_typed_string) {
    Stage s;
    ui::ModalHost host;
    host.frame = s.root.bounds();
    s.root.add(&host);
    std::string result = "-";
    int dismissed = 0;
    auto open = [&] {
        ui::Modal* modal = ui::presentTextEntry(
            {.title = "Password", .secure = true, .minLength = 3},
            [&](const std::string& text) { result = text; }, &host);
        modal->onDismiss = [&] { ++dismissed; };
        s.settle();
    };
    // Keys by position: the entry fills the 400 x 300 host, keyboard at the bottom.
    int top = 300 - ui::metrics::kKeyboardHeight + ui::metrics::kKeyboardTopPadding;
    auto letter = [&](int column) { s.tap(20 + 40 * column, top + 19); };  // q w e r t y ...
    auto enter = [&] { s.tap(350, top + 3 * 44 + 19); };

    open();
    letter(0);
    letter(1);
    enter();  // two characters: below the minimum, return is disabled
    s.settle();
    CHECK_EQ(host.count(), 1u);
    letter(2);
    enter();
    s.settle();
    s.rest(40);
    CHECK_EQ(result, std::string("qwe"));
    CHECK_EQ(host.count(), 0u);
    CHECK_EQ(dismissed, 1);

    result = "-";
    open();
    letter(4);
    s.tap(40, 38);  // Cancel
    s.settle();
    s.rest(40);
    CHECK_EQ(result, std::string("-"));
    CHECK_EQ(dismissed, 2);

    // Where no status bar is drawn over the host (Setup) the bar sits at the top.
    host.topInset = 0;
    open();
    s.tap(40, 18);  // Cancel, 20 px higher
    s.settle();
    s.rest(40);
    CHECK_EQ(dismissed, 3);
}
