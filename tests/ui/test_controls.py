#!/usr/bin/env python3
"""Scenario test of the toolkit's controls against the simulator's gallery.

    tools/env.sh python3 tests/ui/test_controls.py

Each test opens one gallery page with the console command `gallery <page>`, drives
it with taps and drags, asserts on the gallery's fields in `state` (prefix g_), and
writes captures of rest, pressed and mid-animation states to
build/host/shots/controls/ for review.
"""
import os
import shutil
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, "tools"))
from simctl import Sim  # noqa: E402

SHOTS = os.path.join(ROOT, "build", "host", "shots", "controls")

# Pages lay their controls out in a column from y = 64 (status bar 20, navigation
# bar 36, 8 of padding).
BACK_BUTTON = (24, 38)

# Keyboard geometry in a full-screen text entry: four rows of 38 px keys from
# y = 119 with a 44 px pitch; letter keys are 36 wide at a 40 px pitch.
KEY_ROWS = [138, 182, 226, 270]
LETTERS = {}
for row, (keys, x0) in enumerate([("qwertyuiop", 20), ("asdfghjkl", 40), ("zxcvbnm", 80)]):
    for i, ch in enumerate(keys):
        LETTERS[ch] = (x0 + 40 * i, KEY_ROWS[row])
NUMBERS = {}
for row, keys in enumerate(["1234567890", "-/:;()$&@\""]):
    for i, ch in enumerate(keys):
        NUMBERS[ch] = (20 + 40 * i, KEY_ROWS[row])
for i, ch in enumerate(".,?!'"):
    NUMBERS[ch] = (92 + 54 * i, KEY_ROWS[2])
SYMBOLS = {}
for i, ch in enumerate("[]{}#%^*+="):
    SYMBOLS[ch] = (20 + 40 * i, KEY_ROWS[0])
for i, ch in enumerate("_\\|~<>`"):
    SYMBOLS[ch] = (80 + 40 * i, KEY_ROWS[1])
SHIFT = (28, KEY_ROWS[2])       # on the letters plane; "#+=" / "123" on the others
BACKSPACE = (372, KEY_ROWS[2])
PLANE = (40, KEY_ROWS[3])       # "123" / "ABC"
SPACE = (190, KEY_ROWS[3])
RETURN = (350, KEY_ROWS[3])


def shot(sim, name):
    return sim.shot(os.path.join(SHOTS, name + ".png"))


def record(sim, name, ms):
    directory = os.path.join(SHOTS, name)
    shutil.rmtree(directory, ignore_errors=True)
    sim.record(directory, ms)


def expect(sim, **want):
    state = sim.state()
    for key, value in want.items():
        assert state[key] == value, f"{key}: expected {value!r}, got {state[key]!r}"
    return state


def pressed_shot(sim, name, x, y):
    """Captures the look of a control while a finger rests on it, then lifts."""
    sim.touch("down", x, y)
    shot(sim, name)
    sim.touch("up", x, y)
    sim.advance(200)


def mid_shot(sim, name, x, y, ms=80):
    """Taps, then captures `ms` into the animation the tap started."""
    sim.settle(False)
    sim.touch("down", x, y)
    sim.touch("up", x, y)
    sim.advance(ms)
    shot(sim, name)
    sim.settle(True)
    sim.advance(400)


class Typist:
    """Types a string on the on-screen keyboard, switching planes as needed."""

    def __init__(self, sim):
        self.sim = sim
        self.plane = "letters"

    def go(self, plane):
        if self.plane == plane:
            return
        if plane == "symbols":
            self.go("numbers")
            self.sim.tap(*SHIFT)  # "#+=" sits where shift is
        else:  # "123" and "ABC" share the bottom-left key
            if self.plane == "symbols" and plane == "numbers":
                self.sim.tap(*SHIFT)
            else:
                self.sim.tap(*PLANE)
        self.plane = plane

    def type(self, text):
        for ch in text:
            if ch == " ":
                self.sim.tap(*SPACE)
            elif ch.lower() in LETTERS:
                self.go("letters")
                if ch.isupper():
                    self.sim.tap(*SHIFT)
                self.sim.tap(*LETTERS[ch.lower()])
            elif ch in NUMBERS:
                if self.plane == "letters":
                    self.go("numbers")
                # The punctuation row is on both the numbers and the symbols plane.
                if self.plane == "symbols" and ch not in ".,?!'":
                    self.go("numbers")
                self.sim.tap(*NUMBERS[ch])
            else:
                self.go("symbols")
                self.sim.tap(*SYMBOLS[ch])


def test_root(sim):
    sim.request("gallery")
    sim.advance(100)
    expect(sim, g_depth=1)
    shot(sim, "root")
    pressed_shot(sim, "root_row_pressed", 200, 124)  # first row: the card's top corners
    expect(sim, g_depth=2)
    sim.tap(*BACK_BUTTON)
    expect(sim, g_depth=1)
    # A drag that starts on a row scrolls instead: the press lets go and nothing opens.
    sim.drag(200, 200, 200, 120)
    state = expect(sim, g_depth=1)
    assert state["g_scroll"] > 40, state
    shot(sim, "root_scrolled")  # large title collapsed into the bar


def test_buttons(sim):
    sim.request("gallery buttons")
    sim.advance(100)
    shot(sim, "buttons")
    sim.tap(72, 82)
    expect(sim, g_taps=1)
    pressed_shot(sim, "buttons_filled_pressed", 72, 82)
    pressed_shot(sim, "buttons_outlined_pressed", 200, 82)
    pressed_shot(sim, "buttons_plain_pressed", 328, 82)
    pressed_shot(sim, "buttons_icon_pressed", 122, 180)
    pressed_shot(sim, "buttons_icon_filled_pressed", 182, 180)
    expect(sim, g_taps=6)
    # Disabled buttons do nothing.
    sim.tap(72, 128)
    sim.tap(200, 128)
    sim.tap(306, 180)
    expect(sim, g_taps=6)
    # Leaving the button cancels the tap; coming back before lifting restores it.
    sim.touch("down", 72, 82)
    sim.touch("move", 72, 140)
    shot(sim, "buttons_dragged_out")
    sim.touch("up", 72, 140)
    expect(sim, g_taps=6)
    sim.touch("down", 72, 82)
    sim.touch("move", 72, 140)
    sim.touch("move", 76, 84)
    sim.touch("up", 76, 84)
    expect(sim, g_taps=7)
    # The 28 px bar button (y 166..194) answers within a 36 px target.
    sim.tap(26, 163)
    expect(sim, g_taps=8)
    sim.tap(26, 158)
    expect(sim, g_taps=8)


def test_toggles(sim):
    sim.request("gallery toggles")
    sim.advance(100)
    shot(sim, "toggles")
    mid_shot(sim, "toggles_switch_mid", 33, 82)
    expect(sim, g_switch=True)
    sim.drag(45, 82, 15, 82)  # drag the knob back
    expect(sim, g_switch=False)
    sim.drag(21, 82, 30, 82)  # not far enough: springs back
    expect(sim, g_switch=False)
    sim.tap(33, 82)
    expect(sim, g_switch=True)

    sim.tap(265, 82)  # stepper +
    sim.tap(265, 82)
    expect(sim, g_stepper=5)
    sim.tap(223, 82)
    expect(sim, g_stepper=4)
    pressed_shot(sim, "toggles_stepper_pressed", 265, 82)
    sim.hold(265, 82, 1200)  # auto-repeat up to the maximum
    expect(sim, g_stepper=10)

    sim.tap(164, 124)  # tap the slider's middle
    expect(sim, g_slider=50)
    sim.drag(164, 124, 240, 124)
    state = sim.state()
    assert 72 <= state["g_slider"] <= 80, state
    sim.touch("down", 240, 124)
    shot(sim, "toggles_slider_held")
    sim.touch("up", 240, 124)

    mid_shot(sim, "toggles_segment_mid", 265, 163)
    expect(sim, g_segment=2)
    sim.tap(60, 163)
    expect(sim, g_segment=0)

    sim.drag(360, 150, 360, 120)  # level slider: up 30 of 150 px
    expect(sim, g_level=80)
    sim.drag(360, 150, 360, 290)
    expect(sim, g_level=0)
    shot(sim, "toggles_level_empty")
    sim.drag(360, 200, 360, 50)
    expect(sim, g_level=100)
    shot(sim, "toggles_after")


def list_row_y(sim, index):
    """Screen y of the middle of row `index` of the list page's second section."""
    return 296 + 40 * index + 20 - sim.state()["g_scroll"]


def test_list(sim):
    sim.request("gallery list")
    sim.advance(100)
    shot(sim, "list")
    mid_shot(sim, "list_switch_mid", 355, 124)
    expect(sim, g_wifi=False)  # the row's reload kept the switch and its animation
    shot(sim, "list_switch_off")
    pressed_shot(sim, "list_row_pressed", 150, 164)
    expect(sim, g_taps=1)

    sim.drag(200, 230, 200, 90)
    state = sim.state()
    assert state["g_scroll"] > 100, state
    shot(sim, "list_scrolled")
    sim.tap(150, list_row_y(sim, 1))
    expect(sim, g_checked=1)
    assert sim.state()["g_scroll"] == state["g_scroll"], "reload must keep the scroll position"
    shot(sim, "list_checked")

    # Swipe left part of the way: the row rests open on its delete capsule.
    y = list_row_y(sim, 2)
    sim.touch("down", 300, y)
    sim.touch("move", 280, y)
    sim.touch("move", 250, y)
    shot(sim, "list_swipe_dragging")
    sim.touch("move", 240, y)
    sim.touch("up", 240, y)
    sim.advance(300)
    shot(sim, "list_swipe_open")
    expect(sim, g_items=4)
    # A tap elsewhere on the row closes it without acting.
    sim.tap(100, y)
    expect(sim, g_items=4, g_checked=1)
    # Open again and tap the capsule.
    sim.drag(300, y, 230, y)
    sim.tap(350, y)
    expect(sim, g_items=3)
    # A full swipe deletes at once.
    y = list_row_y(sim, 0)
    sim.settle(False)
    sim.drag(360, y, 60, y)
    sim.advance(60)
    shot(sim, "list_swipe_full")
    sim.settle(True)
    sim.advance(400)
    expect(sim, g_items=2)
    shot(sim, "list_after_delete")
    # A vertical drag over a swipeable row still scrolls.
    before = sim.state()["g_scroll"]
    sim.drag(200, list_row_y(sim, 0), 200, list_row_y(sim, 0) + 60)
    assert sim.state()["g_scroll"] < before
    expect(sim, g_items=2)


def test_pickers(sim):
    sim.request("gallery pickers")
    sim.advance(100)
    shot(sim, "pickers_wheel")
    sim.drag(200, 177, 200, 117)  # two rows up
    expect(sim, g_wheel=2)
    sim.tap(200, 207)  # the row below the band
    expect(sim, g_wheel=3)
    sim.drag(200, 177, 200, 290)  # far past the first item: springs back to it
    expect(sim, g_wheel=0)
    sim.settle(False)
    sim.swipe(200, 220, 200, 140, 120)  # a flick spins and snaps
    sim.advance(120)
    shot(sim, "pickers_wheel_spinning")
    sim.settle(True)
    sim.advance(1500)
    state = sim.state()
    assert not state["animating"] and 3 <= state["g_wheel"] <= 6, state
    shot(sim, "pickers_wheel_settled")

    sim.tap(153, 79)  # 24 h
    shot(sim, "pickers_time24")
    sim.drag(164, 177, 164, 147)
    expect(sim, g_hour=8, g_minute=30)
    sim.drag(236, 177, 236, 237)
    expect(sim, g_hour=8, g_minute=28)
    sim.drag(164, 150, 164, 270)  # hours wrap: 8 - 4 - 8 more
    expect(sim, g_hour=4)
    for _ in range(2):
        sim.drag(164, 130, 164, 280)
    expect(sim, g_hour=18)

    sim.tap(247, 79)  # 12 h, still showing its initial 7:30 AM
    shot(sim, "pickers_time12")
    sim.tap(266, 207)  # PM, the row below the band on the period wheel
    expect(sim, g_hour=19, g_minute=30)
    shot(sim, "pickers_time12_pm")

    sim.tap(341, 79)  # duration
    sim.drag(257, 177, 257, 207)  # seconds: one row down wraps 0 to 59
    expect(sim, g_duration=59)
    sim.drag(183, 177, 183, 117)
    expect(sim, g_duration=2 * 60 + 59)
    sim.drag(109, 177, 109, 147)
    expect(sim, g_duration=3600 + 2 * 60 + 59)
    shot(sim, "pickers_duration")


def test_text(sim):
    sim.request("gallery text")
    sim.advance(100)
    sim.settle(False)
    sim.tap(200, 82)
    sim.advance(120)
    shot(sim, "text_entry_rising")
    sim.settle(True)
    sim.advance(600)
    expect(sim, g_modals=1)
    shot(sim, "text_entry_empty")

    typist = Typist(sim)
    typist.type("Pa")
    # The blinking cursor never lets the UI rest, so a settling tap would run past
    # the one second for which the last character shows.
    sim.settle(False)
    sim.tap(*LETTERS["s"])
    sim.advance(200)
    shot(sim, "text_secure_reveal")  # the last character still in clear
    sim.settle(True)
    sim.advance(1100)
    shot(sim, "text_secure_dots")
    sim.tap(*RETURN)  # disabled below the minimum length
    expect(sim, g_modals=1, g_text="")
    sim.touch("down", *LETTERS["g"])
    shot(sim, "text_key_pressed")
    sim.touch("move", *LETTERS["s"])  # sliding to another key types that one
    sim.touch("up", *LETTERS["s"])
    typist.type("-w0rd!")
    shot(sim, "text_numbers_plane")
    typist.go("symbols")
    shot(sim, "text_symbols_plane")
    typist.type("[x]")
    # Backspace: three taps, then caps lock by double tap, a touch in a gap, and
    # auto-repeat on hold.
    for _ in range(3):
        sim.tap(*BACKSPACE)
    typist.go("letters")
    sim.settle(False)
    sim.tap(*SHIFT)
    sim.advance(60)
    sim.tap(*SHIFT)
    sim.settle(True)
    sim.advance(200)
    shot(sim, "text_caps_lock")
    sim.tap(*LETTERS["a"])
    sim.tap(39, 138)  # the gap between q and w, nearer q
    sim.tap(200, 160)  # between the first two rows, nearer t than g
    sim.tap(*SHIFT)   # caps off
    sim.hold(*BACKSPACE, 700)  # the three capitals and then some
    sim.tap(399, 299)  # the corner belongs to the return key
    state = expect(sim, g_modals=0)
    text = state["g_text"]
    assert "Pass-w0rd!".startswith(text) and 4 <= len(text) <= 9, text

    # Typing everything a Wi-Fi password may contain.
    sim.tap(200, 126)  # the search entry: not secure, seeded with the last text
    sim.advance(600)
    for _ in range(len(text)):
        sim.tap(*BACKSPACE)
    phrase = "Hi there, it's 100% {ok} <a|b> #1 ~_^ `x`\\ and then (some) more; $5 & \"quotes\" @ 3/4 = [y]: *+"
    Typist(sim).type(phrase)
    shot(sim, "text_long_scrolled")  # longer than the field: the end shows
    sim.tap(*RETURN)
    expect(sim, g_modals=0, g_text=phrase)
    shot(sim, "text_result")

    # Clear button and Cancel.
    sim.tap(200, 126)
    sim.advance(600)
    sim.tap(372, 78)  # the field's clear button
    shot(sim, "text_cleared")
    Typist(sim).type("abc")
    sim.tap(40, 38)  # Cancel
    sim.advance(600)
    expect(sim, g_modals=0, g_text=phrase)


def test_tabs(sim):
    sim.request("gallery tabs")
    sim.advance(100)
    shot(sim, "tabs_alarms")
    sim.tap(355, 124)  # the first alarm's switch
    shot(sim, "tabs_alarm_off")
    mid_shot(sim, "tabs_moving", 200, 266, 40)
    expect(sim, g_tab=1)
    shot(sim, "tabs_stopwatch")
    sim.tap(264, 266)
    expect(sim, g_tab=2)
    shot(sim, "tabs_timer")
    sim.tap(136, 266)
    expect(sim, g_tab=0)
    # The tab kept its state while hidden, and scrolls under the floating bar.
    sim.drag(200, 200, 200, 80)
    shot(sim, "tabs_alarms_scrolled")
    assert sim.state()["g_scroll"] > 60


def test_modals(sim):
    sim.request("gallery modals")
    sim.advance(100)
    sim.tap(200, 82)
    expect(sim, g_modals=1)
    shot(sim, "alert_one")
    sim.tap(20, 280)  # an alert does not leave by a tap on the backdrop
    expect(sim, g_modals=1)
    sim.tap(200, 185)
    expect(sim, g_modals=0)

    sim.settle(False)
    sim.tap(200, 126)
    sim.advance(60)
    shot(sim, "alert_appearing")
    sim.settle(True)
    sim.advance(400)
    shot(sim, "alert_two")
    pressed_shot(sim, "alert_two_pressed", 266, 185)  # bottom-right corner follows the card
    sim.advance(400)
    expect(sim, g_modals=0, g_alert="delete")
    sim.tap(200, 126)
    sim.tap(134, 185)
    expect(sim, g_modals=0, g_alert="cancel")

    sim.tap(200, 170)
    shot(sim, "alert_three")
    pressed_shot(sim, "alert_three_pressed", 200, 225)
    sim.advance(400)
    expect(sim, g_modals=0, g_alert="later")
    sim.tap(200, 170)
    sim.tap(200, 145)
    expect(sim, g_alert="now")

    sim.settle(False)
    sim.tap(200, 214)
    sim.advance(120)
    shot(sim, "action_sheet_rising")
    sim.settle(True)
    sim.advance(600)
    shot(sim, "action_sheet")
    pressed_shot(sim, "action_sheet_pressed", 200, 220)
    sim.advance(600)
    expect(sim, g_modals=0, g_alert="trash")
    sim.tap(200, 214)
    sim.advance(600)
    pressed_shot(sim, "action_sheet_cancel_pressed", 200, 268)
    sim.advance(600)
    expect(sim, g_modals=0, g_alert="trash")
    sim.tap(200, 214)
    sim.advance(600)
    sim.tap(200, 60)  # the backdrop dismisses an action sheet
    sim.advance(600)
    expect(sim, g_modals=0, g_alert="trash")
    sim.tap(200, 214)
    sim.advance(600)
    sim.tap(200, 180)
    sim.advance(600)
    expect(sim, g_alert="use")


def test_static(sim):
    sim.request("gallery empty")
    sim.advance(100)
    shot(sim, "empty")
    sim.request("gallery charts")
    sim.advance(100)
    shot(sim, "charts")


def main():
    shutil.rmtree(SHOTS, ignore_errors=True)
    os.makedirs(SHOTS)
    tests = [test_root, test_buttons, test_toggles, test_list, test_pickers, test_text,
             test_tabs, test_modals, test_static]
    with Sim(os.environ.get("SIM_BINARY"), args=["--demo"]) as sim:  # default: build/host/sim
        for test in tests:
            test(sim)
            print(f"ok   {test.__name__}")
    print(f"{len(tests)} scenarios passed; captures in {os.path.relpath(SHOTS, ROOT)}")


if __name__ == "__main__":
    main()
