#!/usr/bin/env python3
"""Scenario test of the Calculator app against the simulator.

    tools/env.sh python3 tests/ui/test_calculator.py

Presses the keys by their place on the keypad, asserts on the app's fields in
`state` (calc_display, calc_op, calc_clear, calc_error), and writes captures to
build/host/shots/calculator/ for review.
"""
import os
import shutil
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, "tools"))
from simctl import Sim  # noqa: E402

SHOTS = os.path.join(ROOT, "build", "host", "shots", "calculator")

# Five columns of 48 px keys at a 54 px pitch from x = 68, four rows from y = 74.
LAYOUT = ["789/A",
          "456*N",
          "123-%",
          "0.<+="]
KEYS = {ch: (92 + 54 * col, 98 + 54 * row) for row, line in enumerate(LAYOUT) for col, ch in enumerate(line)}


def shot(sim, name):
    return sim.shot(os.path.join(SHOTS, name + ".png"))


def press(sim, keys):
    """A: AC / C, N: +/-, <: backspace; the rest are the characters on the keys."""
    for ch in keys:
        sim.tap(*KEYS[ch])


def expect(sim, **want):
    state = sim.state()
    for key, value in want.items():
        assert state[key] == value, f"{key}: expected {value!r}, got {state[key]!r}"
    return state


def clear(sim):
    press(sim, "AA")
    expect(sim, calc_display="0", calc_op="", calc_clear="AC", calc_error=False)


def test_open(sim):
    sim.request("open calculator")
    expect(sim, scene="app", app="calculator", calc_display="0", calc_clear="AC", calc_op="", calc_error=False)
    shot(sim, "01_zero")


def test_idle_draws_nothing(sim):
    sim.advance(300)
    sim.perf(reset=True)
    sim.advance(2000)
    assert sim.perf()["frames"] == 0, "the idle calculator must not draw"
    press(sim, "5")
    sim.advance(300)
    sim.perf(reset=True)
    sim.advance(2000)
    assert sim.perf()["frames"] == 0, "nor with a number on the display"
    clear(sim)


def test_entry(sim):
    press(sim, "1234")
    expect(sim, calc_display="1,234", calc_clear="C")
    press(sim, ".50")
    expect(sim, calc_display="1,234.50")
    shot(sim, "02_entry")
    press(sim, "..")  # one point only
    expect(sim, calc_display="1,234.50")
    press(sim, "<<")
    expect(sim, calc_display="1,234.")
    press(sim, "<<")
    expect(sim, calc_display="123")
    press(sim, "<<<<")
    expect(sim, calc_display="0", calc_clear="C")
    press(sim, "A")
    expect(sim, calc_display="0", calc_clear="AC")
    press(sim, "007")
    expect(sim, calc_display="7")
    press(sim, "N")
    expect(sim, calc_display="-7")
    shot(sim, "03_negative")
    press(sim, "N")
    expect(sim, calc_display="7")
    press(sim, "%")
    expect(sim, calc_display="0.07")
    clear(sim)


def test_pressed_key(sim):
    for name, key in (("04_digit_pressed", "5"), ("05_operator_pressed", "*"), ("06_function_pressed", "A")):
        sim.touch("down", *KEYS[key])
        shot(sim, name)
        sim.touch("up", *KEYS[key])
        sim.advance(200)
    expect(sim, calc_display="0", calc_op="*", calc_clear="AC")  # 5, times, C
    # A finger that slides off the key does not press it.
    sim.drag(*KEYS["9"], KEYS["9"][0], KEYS["9"][1] - 60)
    expect(sim, calc_display="0", calc_op="*")
    clear(sim)


def test_operators(sim):
    press(sim, "12+")
    expect(sim, calc_display="12", calc_op="+")
    shot(sim, "07_operator_pending")
    press(sim, "*")  # changed my mind
    expect(sim, calc_display="12", calc_op="*")
    press(sim, "3")
    expect(sim, calc_display="3", calc_op="")
    press(sim, "-")  # the product shows as the chain continues
    expect(sim, calc_display="36", calc_op="-")
    press(sim, "6/")
    expect(sim, calc_display="30", calc_op="/")
    shot(sim, "08_chain_result_pending_divide")
    press(sim, "4=")
    expect(sim, calc_display="7.5", calc_op="")
    shot(sim, "09_result")
    clear(sim)

    for keys, result in (("2+3=", "5"), ("2-3=", "-1"), ("6*7=", "42"), ("1/8=", "0.125"),
                         (".1+.2=", "0.3"), ("2+3*4=", "20"), ("1/3*3=", "1"),
                         ("200+10%=", "220"), ("5N*3=", "-15"), ("5+N3=", "2")):
        press(sim, keys)
        expect(sim, calc_display=result)
        clear(sim)


def test_repeated_equals(sim):
    press(sim, "2+3=")
    expect(sim, calc_display="5")
    press(sim, "=")
    expect(sim, calc_display="8")
    press(sim, "==")
    expect(sim, calc_display="14")
    press(sim, "4=")  # the same addition on a new number
    expect(sim, calc_display="7")
    clear(sim)


def test_clear_entry(sim):
    press(sim, "5+3")
    expect(sim, calc_display="3", calc_clear="C", calc_op="")
    press(sim, "A")  # C: the 3 goes, the addition stays and is highlighted again
    expect(sim, calc_display="0", calc_clear="AC", calc_op="+")
    press(sim, "4=")
    expect(sim, calc_display="9")
    press(sim, "A")
    expect(sim, calc_display="0", calc_clear="AC")
    clear(sim)


def test_long_numbers(sim):
    press(sim, "123456789")
    expect(sim, calc_display="123,456,789")
    shot(sim, "10_nine_digits")
    press(sim, "012345")  # twelve digits fit, in the smaller face; the rest are ignored
    expect(sim, calc_display="123,456,789,012")
    shot(sim, "11_twelve_digits_small_face")
    press(sim, "N")
    expect(sim, calc_display="-123,456,789,012")
    shot(sim, "12_twelve_digits_negative")
    clear(sim)
    press(sim, "2/3=")
    expect(sim, calc_display="0.66666666667")
    shot(sim, "13_repeating_fraction")
    clear(sim)


def test_errors(sim):
    press(sim, "5/0=")
    expect(sim, calc_error=True, calc_display="", calc_clear="AC", calc_op="")
    shot(sim, "14_division_by_zero")
    press(sim, "+=%N<")  # nothing but a digit or AC leaves the error
    expect(sim, calc_error=True)
    press(sim, "A")
    expect(sim, calc_error=False, calc_display="0")
    press(sim, "5/0=7")
    expect(sim, calc_error=False, calc_display="7")
    clear(sim)
    press(sim, "999999999999+1=")  # a thirteenth digit does not fit
    expect(sim, calc_error=True)
    clear(sim)


def test_survives_leaving(sim):
    press(sim, "42*")
    sim.request("home")
    expect(sim, scene="home")
    sim.request("open calculator")
    expect(sim, app="calculator", calc_display="42", calc_op="*")
    press(sim, "2=")
    expect(sim, calc_display="84")
    clear(sim)


def test_english_and_dark(sim):
    # A change of language restarts the app in the new language.
    press(sim, "7")
    sim.request("set language en")
    expect(sim, app="calculator", calc_display="0")
    press(sim, "1234.5+")
    shot(sim, "15_english")
    press(sim, "A5/0=")
    expect(sim, calc_error=True)
    shot(sim, "16_english_error")
    sim.request("set language zh")
    expect(sim, app="calculator", calc_error=False, calc_display="0")
    press(sim, "98765.4-")
    sim.request("set appearance 1")
    sim.advance(100)
    shot(sim, "17_dark")
    sim.request("set appearance 0")
    clear(sim)


def main():
    shutil.rmtree(SHOTS, ignore_errors=True)
    os.makedirs(SHOTS)
    tests = [test_open, test_idle_draws_nothing, test_entry, test_pressed_key, test_operators,
             test_repeated_equals, test_clear_entry, test_long_numbers, test_errors,
             test_survives_leaving, test_english_and_dark]
    with Sim(os.environ.get("SIM_BINARY")) as sim:  # default: build/host/sim
        sim.request("set autolock 0")  # the scenarios, not the idle timer, decide what is on screen
        for test in tests:
            test(sim)
            print(f"ok   {test.__name__}")
    print(f"{len(tests)} scenarios passed; captures in {os.path.relpath(SHOTS, ROOT)}")


if __name__ == "__main__":
    main()
