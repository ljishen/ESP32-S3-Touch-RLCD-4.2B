#!/usr/bin/env python3
"""Scenario test of the Clock app against the simulator.

    tools/env.sh python3 tests/ui/test_clock.py

Drives the Alarm, Stopwatch and Timer tabs with taps and drags, asserts on the
app's fields in `state` (clock_*, sw_*, timer_*), and writes captures to
build/host/shots/clock/ for review. Alarm times are set on the wheels, so nothing depends on the time of day.
"""
import os
import shutil
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, "tools"))
from simctl import Sim  # noqa: E402

SHOTS = os.path.join(ROOT, "build", "host", "shots", "clock")

TABS = {"alarm": (136, 266), "stopwatch": (200, 266), "timer": (264, 266)}
# The circular buttons either side of the tab bar (Stopwatch and Timer).
LEFT, RIGHT = (50, 266), (350, 266)

# Alarm list: navigation bar buttons, and 52 px rows from y = 104.
ADD, EDIT = (374, 38), (338, 38)
SWITCH_X, DELETE_X = 358, 360


def row_y(index):
    return 130 + 52 * index


# Alarm editor (a sheet whose content starts at y = 36).
CANCEL, SAVE = (36, 54), (358, 54)
BAND_Y = 149                              # the wheels' selected row; rows are 30 px
HOUR_24, MINUTE_24 = 80, 152              # wheel centres in 24-hour form
HOUR_12, MINUTE_12, PERIOD_12 = 50, 122, 182
DAYS = [(30 + 340 * i // 6, 264) for i in range(7)]   # Monday first
NEW_LABEL, NEW_SNOOZE = (300, 129), (365, 169)       # the two rows of a new alarm
EDIT_LABEL, EDIT_SNOOZE, EDIT_DELETE = (300, 102), (365, 142), (300, 196)

# Timer: the duration wheels and the three recent durations under them.
TIMER_BAND_Y = 103
TIMER_HOURS, TIMER_MINUTES, TIMER_SECONDS = 109, 183, 257
PRESET_Y = 210

# The keyboard of a full-screen text entry (see test_controls.py).
KEY_ROWS = [138, 182, 226, 270]
LETTERS = {}
for _row, (_keys, _x0) in enumerate([("qwertyuiop", 20), ("asdfghjkl", 40), ("zxcvbnm", 80)]):
    for _i, _ch in enumerate(_keys):
        LETTERS[_ch] = (_x0 + 40 * _i, KEY_ROWS[_row])
BACKSPACE, RETURN = (372, KEY_ROWS[2]), (350, KEY_ROWS[3])


def shot(sim, name):
    return sim.shot(os.path.join(SHOTS, name + ".png"))


def expect(sim, **want):
    state = sim.state()
    for key, value in want.items():
        assert state[key] == value, f"{key}: expected {value!r}, got {state[key]!r}"
    return state


def between(sim, key, low, high):
    value = sim.state()[key]
    assert low <= value <= high, f"{key}: expected {low}..{high}, got {value}"
    return value


def frames_during(sim, ms):
    sim.perf(reset=True)
    sim.advance(ms)
    return sim.perf()["frames"]


def assert_idle(sim, what):
    sim.advance(400)
    assert frames_during(sim, 2000) == 0, f"{what} must not draw while nothing changes"


def turn(sim, x, rows, band=BAND_Y):
    """Turns the wheel at x by `rows` items (positive: later values), three at a time."""
    while rows != 0:
        step = max(-3, min(3, rows))
        sim.drag(x, band, x, band - 30 * step)
        rows -= step


def draft_time(sim):
    draft = sim.state()["clock_draft"]
    return int(draft[0:2]), int(draft[3:5])


def set_time(sim, hour, minute):
    """Turns the editor's 24-hour wheels to a time, the short way round."""
    def rows(delta, count):
        delta %= count
        return delta - count if delta > count // 2 else delta
    now = draft_time(sim)
    turn(sim, HOUR_24, rows(hour - now[0], 24))
    turn(sim, MINUTE_24, rows(minute - now[1], 60))
    assert draft_time(sim) == (hour, minute), sim.state()["clock_draft"]


def add_alarm(sim, hour, minute):
    sim.tap(*ADD)
    set_time(sim, hour, minute)
    sim.tap(*SAVE)


def relaunch(sim, route=""):
    """A cold start of the app, as after another app was used."""
    sim.request("open calculator")
    sim.request(f"open clock {route}".strip())


# ---- Alarm ------------------------------------------------------------------


def test_empty(sim):
    sim.request("open clock")
    expect(sim, scene="app", app="clock", screen="闹钟", clock_tab="alarm", clock_alarms="",
           clock_editing=False, clock_draft="", overlay="none")
    shot(sim, "01_alarm_empty")
    assert_idle(sim, "the alarm list")
    sim.tap(*EDIT)  # there is no Edit button without alarms
    expect(sim, clock_editing=False, overlay="none")


def test_add_alarm(sim):
    sim.tap(*ADD)
    state = expect(sim, overlay="modal")
    # It starts from the time now (which the status bar shows), ringing once, with snooze.
    assert state["clock_draft"][5:] == ",1,0,1,", state["clock_draft"]
    shot(sim, "02_add_sheet")
    hour, minute = draft_time(sim)
    turn(sim, HOUR_24, 2)
    assert draft_time(sim) == ((hour + 2) % 24, minute)
    turn(sim, MINUTE_24, -1)
    assert draft_time(sim) == ((hour + 2) % 24, (minute - 1) % 60)  # the wheels wrap separately
    set_time(sim, 6, 30)
    expect(sim, clock_draft="06:30,1,0,1,")

    for day in DAYS[:5]:
        sim.tap(*day)
    expect(sim, clock_draft="06:30,1,31,1,")
    sim.tap(*DAYS[5])
    expect(sim, clock_draft="06:30,1,63,1,")
    shot(sim, "03_add_repeat_days")
    sim.tap(*DAYS[5])
    expect(sim, clock_draft="06:30,1,31,1,")
    sim.touch("down", *DAYS[6])
    shot(sim, "04_add_day_pressed")
    sim.touch("up", *DAYS[6])
    sim.tap(*DAYS[6])
    expect(sim, clock_draft="06:30,1,31,1,")

    sim.tap(*NEW_SNOOZE)
    expect(sim, clock_draft="06:30,1,31,0,")
    sim.tap(*NEW_LABEL)
    shot(sim, "05_label_entry")
    for ch in "gymx":
        sim.tap(*LETTERS[ch])
    sim.tap(*BACKSPACE)
    shot(sim, "06_label_typed")
    sim.tap(*RETURN)
    expect(sim, overlay="modal", clock_draft="06:30,1,31,0,gym")
    shot(sim, "07_add_filled_in")
    assert_idle(sim, "the alarm editor")

    sim.tap(*SAVE)
    expect(sim, overlay="none", clock_draft="", clock_alarms="06:30,1,31,0,gym")
    shot(sim, "08_alarm_list_one")


def test_add_cancelled(sim):
    sim.tap(*ADD)
    turn(sim, HOUR_24, 1)
    sim.tap(*CANCEL)
    expect(sim, overlay="none", clock_alarms="06:30,1,31,0,gym")
    # Dragging the sheet down by its header discards as well.
    sim.tap(*ADD)
    expect(sim, overlay="modal")
    sim.swipe(200, 46, 200, 250, 200)
    expect(sim, overlay="none", clock_draft="", clock_alarms="06:30,1,31,0,gym")
    # And so does a tap on the label entry's Cancel followed by the sheet's.
    sim.tap(*ADD)
    sim.tap(*NEW_LABEL)
    sim.tap(*LETTERS["z"])
    sim.tap(36, 40)  # the entry's Cancel
    state = expect(sim, overlay="modal")
    assert state["clock_draft"][5:] == ",1,0,1,", state["clock_draft"]
    sim.tap(*CANCEL)
    expect(sim, overlay="none")


def test_more_alarms(sim):
    add_alarm(sim, 21, 41)
    expect(sim, clock_alarms="06:30,1,31,0,gym;21:41,1,0,1,")
    sim.tap(*ADD)
    set_time(sim, 12, 45)
    sim.tap(*DAYS[5])
    sim.tap(*DAYS[6])
    sim.tap(*SAVE)
    # Kept in order of time of day.
    expect(sim, clock_alarms="06:30,1,31,0,gym;12:45,1,96,1,;21:41,1,0,1,")
    shot(sim, "09_alarm_list_three")
    assert_idle(sim, "the alarm list")


def test_switch(sim):
    sim.tap(SWITCH_X, row_y(1))
    expect(sim, clock_alarms="06:30,1,31,0,gym;12:45,0,96,1,;21:41,1,0,1,")
    shot(sim, "10_alarm_switched_off")
    sim.tap(SWITCH_X, row_y(1))
    expect(sim, clock_alarms="06:30,1,31,0,gym;12:45,1,96,1,;21:41,1,0,1,")
    sim.touch("down", 100, row_y(0))
    shot(sim, "11_alarm_row_pressed")
    sim.touch("up", 100, row_y(0))
    expect(sim, overlay="modal")
    sim.tap(*CANCEL)


def test_edit_alarm(sim):
    sim.tap(100, row_y(0))
    expect(sim, overlay="modal", clock_draft="06:30,1,31,0,gym")
    shot(sim, "12_edit_sheet")
    turn(sim, MINUTE_24, 15)
    sim.tap(*DAYS[0])
    sim.tap(*EDIT_SNOOZE)
    sim.tap(*EDIT_LABEL)
    for ch in "gy":  # the entry starts with the label; change it to "gymgy"
        sim.tap(*LETTERS[ch])
    sim.tap(*RETURN)
    expect(sim, clock_draft="06:45,1,30,1,gymgy")
    sim.tap(*SAVE)
    expect(sim, overlay="none", clock_alarms="06:45,1,30,1,gymgy;12:45,1,96,1,;21:41,1,0,1,")

    # Saving switches an alarm back on; a new time moves it in the list.
    sim.tap(SWITCH_X, row_y(0))
    expect(sim, clock_alarms="06:45,0,30,1,gymgy;12:45,1,96,1,;21:41,1,0,1,")
    sim.tap(100, row_y(0))
    turn(sim, HOUR_24, 8)
    sim.tap(*SAVE)
    expect(sim, clock_alarms="12:45,1,96,1,;14:45,1,30,1,gymgy;21:41,1,0,1,")


def test_delete_alarms(sim):
    # From the editor.
    sim.tap(100, row_y(1))
    expect(sim, clock_draft="14:45,1,30,1,gymgy")
    sim.tap(*EDIT_DELETE)
    expect(sim, overlay="none", clock_alarms="12:45,1,96,1,;21:41,1,0,1,")

    # Edit mode: the switches become delete buttons; rows still open the editor.
    sim.tap(*EDIT)
    expect(sim, clock_editing=True)
    shot(sim, "13_alarm_edit_mode")
    sim.tap(100, row_y(0))
    expect(sim, overlay="modal", clock_draft="12:45,1,96,1,")
    sim.tap(*CANCEL)
    expect(sim, clock_editing=True)
    sim.tap(DELETE_X, row_y(0))
    expect(sim, clock_alarms="21:41,1,0,1,", clock_editing=True)
    sim.tap(*EDIT)  # Done
    expect(sim, clock_editing=False)
    sim.tap(SWITCH_X, row_y(0))  # the switch is back
    expect(sim, clock_alarms="21:41,0,0,1,")

    # Swipe: part of the way shows the delete capsule, a tap on it deletes.
    sim.drag(300, row_y(0), 230, row_y(0))
    shot(sim, "14_alarm_swipe_open")
    expect(sim, clock_alarms="21:41,0,0,1,")
    sim.tap(350, row_y(0))
    expect(sim, clock_alarms="", clock_editing=False)
    shot(sim, "15_alarm_empty_again")

    # A full swipe deletes at once; deleting the last alarm in edit mode ends it.
    add_alarm(sim, 8, 0)
    expect(sim, clock_alarms="08:00,1,0,1,")
    sim.drag(310, row_y(0), 10, row_y(0))
    expect(sim, clock_alarms="")
    add_alarm(sim, 8, 0)
    sim.tap(*EDIT)
    sim.tap(DELETE_X, row_y(0))
    expect(sim, clock_alarms="", clock_editing=False)


def test_alarm_list_follows_the_service(sim):
    sim.request("inject alarm 90")  # as the assistant would add one
    sim.advance(100)
    listed = sim.state()["clock_alarms"]
    assert listed[5:] == ",1,0,1,", listed
    assert_idle(sim, "the alarm list")
    sim.drag(310, row_y(0), 10, row_y(0))
    add_alarm(sim, 23, 11)
    expect(sim, clock_alarms="23:11,1,0,1,")
    sim.request("set time_24h false")
    sim.advance(100)
    shot(sim, "16_alarm_list_12h")
    sim.tap(100, row_y(0))
    expect(sim, clock_draft="23:11,1,0,1,")
    shot(sim, "17_edit_sheet_12h")
    turn(sim, HOUR_12, 1)
    expect(sim, clock_draft="00:11,1,0,1,")  # past 11 PM comes 12 AM
    turn(sim, PERIOD_12, 1)
    expect(sim, clock_draft="12:11,1,0,1,")
    turn(sim, PERIOD_12, -1)
    expect(sim, clock_draft="00:11,1,0,1,")
    turn(sim, MINUTE_12, -1)
    sim.tap(*SAVE)
    expect(sim, clock_alarms="00:10,1,0,1,")
    sim.request("set time_24h true")
    sim.advance(100)


def test_many_alarms(sim):
    # Twelve is the service's limit; the list scrolls under the tab bar and the
    # large title collapses into the bar.
    for minutes in range(100, 1200, 100):
        sim.request(f"inject alarm {minutes}")
    sim.advance(100)
    assert sim.state()["clock_alarms"].count(";") == 11  # with the one already there
    shot(sim, "18_alarm_list_full")
    sim.tap(*ADD)  # disabled at the limit
    expect(sim, overlay="none")
    sim.drag(200, 200, 200, 60)
    shot(sim, "19_alarm_list_scrolled")
    sim.drag(200, 100, 200, 240)
    sim.drag(200, 100, 200, 240)
    sim.tap(*EDIT)
    for _ in range(11):
        sim.tap(DELETE_X, row_y(0))
    sim.tap(*EDIT)
    state = expect(sim, clock_editing=False)
    assert state["clock_alarms"].count(";") == 0 and state["clock_alarms"], state["clock_alarms"]
    sim.drag(310, row_y(0), 10, row_y(0))
    expect(sim, clock_alarms="")


# ---- Tabs and routes --------------------------------------------------------


def test_tabs_and_routes(sim):
    for name, (x, y) in TABS.items():
        sim.tap(x, y)
        expect(sim, clock_tab=name)
    sim.request("open clock alarm")
    expect(sim, app="clock", clock_tab="alarm", screen="闹钟")
    sim.request("open clock timer")
    expect(sim, clock_tab="timer", screen="计时器")
    sim.request("open clock stopwatch")
    expect(sim, clock_tab="stopwatch", screen="秒表")
    sim.request("open clock nowhere")  # unknown routes are ignored
    expect(sim, clock_tab="stopwatch")
    # A route also works from Home, on a suspended or a freshly started app.
    sim.request("home")
    sim.request("open clock timer")
    expect(sim, scene="app", clock_tab="timer")
    relaunch(sim, "stopwatch")
    expect(sim, scene="app", clock_tab="stopwatch")
    relaunch(sim)
    expect(sim, clock_tab="alarm")


# ---- Stopwatch --------------------------------------------------------------


def test_stopwatch(sim):
    sim.request("open clock stopwatch")
    expect(sim, sw_running=False, sw_ms=0, sw_laps=0, sw_text="00:00.00")
    shot(sim, "20_stopwatch_zero")
    assert_idle(sim, "the stopped stopwatch")
    sim.tap(*LEFT)  # Lap is disabled until it runs
    expect(sim, sw_running=False, sw_ms=0, sw_laps=0)

    sim.settle(False)  # a running stopwatch never settles
    sim.tap(*RIGHT)
    expect(sim, sw_running=True)
    assert frames_during(sim, 1000) >= 45, "a running stopwatch draws every frame"
    between(sim, "sw_ms", 1000, 1300)
    sim.advance(3000)
    shot(sim, "21_stopwatch_running")

    sim.tap(*LEFT)
    expect(sim, sw_laps=1, sw_fastest=0, sw_slowest=0)
    sim.advance(400)
    shot(sim, "22_stopwatch_first_lap")
    sim.advance(600)
    sim.tap(*LEFT)  # a short lap
    sim.advance(2500)
    sim.tap(*LEFT)
    expect(sim, sw_laps=3, sw_fastest=2, sw_slowest=1, sw_running=True)
    sim.advance(1210)
    shot(sim, "23_stopwatch_laps")

    sim.tap(*RIGHT)  # Stop
    stopped = expect(sim, sw_running=False)["sw_ms"]
    sim.settle(True)
    sim.advance(500)
    expect(sim, sw_ms=stopped, sw_laps=3)
    shot(sim, "24_stopwatch_stopped")
    assert_idle(sim, "the stopped stopwatch")

    sim.settle(False)
    sim.tap(*RIGHT)  # Start again: it carries on
    sim.advance(1000)
    expect(sim, sw_running=True)
    between(sim, "sw_ms", stopped + 1000, stopped + 1400)
    for _ in range(6):
        sim.advance(700)
        sim.tap(*LEFT)
    expect(sim, sw_laps=9)
    sim.tap(*RIGHT)
    sim.settle(True)
    sim.advance(300)
    shot(sim, "25_stopwatch_many_laps")
    sim.drag(200, 200, 200, 80)  # the laps scroll, above the buttons and the tab bar
    shot(sim, "26_stopwatch_laps_scrolled")
    sim.drag(200, 120, 200, 260)

    sim.tap(*LEFT)  # Reset
    expect(sim, sw_running=False, sw_ms=0, sw_laps=0, sw_fastest=0, sw_slowest=0)
    sim.advance(600)
    shot(sim, "27_stopwatch_reset")
    assert_idle(sim, "the reset stopwatch")


def test_stopwatch_survives_leaving(sim):
    sim.settle(False)
    sim.tap(*RIGHT)
    sim.advance(500)
    sim.request("home")
    sim.advance(1000)
    expect(sim, scene="home", sw_running=True)
    assert frames_during(sim, 2000) == 0, "a stopwatch running in the background draws nothing"
    sim.request("open clock")
    sim.advance(600)
    expect(sim, app="clock", clock_tab="stopwatch", sw_running=True)
    between(sim, "sw_ms", 4000, 5000)
    # Past the hour the readout needs the smaller face.
    sim.request("home")
    sim.advance(3600 * 1000)
    sim.request("open clock stopwatch")
    sim.advance(600)
    sim.tap(*LEFT)
    sim.advance(1500)
    sim.tap(*RIGHT)
    sim.settle(True)
    sim.advance(300)
    between(sim, "sw_ms", 3600 * 1000, 3620 * 1000)
    shot(sim, "28_stopwatch_past_an_hour")
    sim.tap(*LEFT)
    expect(sim, sw_ms=0, sw_laps=0)


# ---- Timer ------------------------------------------------------------------


def test_timer_setting(sim):
    sim.tap(*TABS["timer"])
    expect(sim, clock_tab="timer", timer_state="idle", timer_picker=300, timer_presets="300,600,900")
    shot(sim, "30_timer_setting")
    assert_idle(sim, "the timer's wheels")
    turn(sim, TIMER_MINUTES, 2, TIMER_BAND_Y)
    expect(sim, timer_picker=420)
    turn(sim, TIMER_SECONDS, -15, TIMER_BAND_Y)
    expect(sim, timer_picker=465)
    turn(sim, TIMER_HOURS, 1, TIMER_BAND_Y)
    expect(sim, timer_picker=4065)
    turn(sim, TIMER_HOURS, -1, TIMER_BAND_Y)
    turn(sim, TIMER_SECONDS, 15, TIMER_BAND_Y)
    turn(sim, TIMER_MINUTES, -7, TIMER_BAND_Y)
    expect(sim, timer_picker=0)
    shot(sim, "31_timer_zero_start_disabled")
    sim.tap(*RIGHT)  # nothing to count down
    expect(sim, timer_state="idle")
    turn(sim, TIMER_MINUTES, 1, TIMER_BAND_Y)
    turn(sim, TIMER_SECONDS, 30, TIMER_BAND_Y)
    expect(sim, timer_picker=90)


def test_timer_run(sim):
    sim.settle(False)
    sim.tap(*RIGHT)
    expect(sim, timer_state="running", timer_seconds=90)
    sim.advance(200)
    shot(sim, "32_timer_started")
    # The 90 s ring loses about 6.6 px a second, and the countdown changes once.
    drawn = frames_during(sim, 1000)
    assert 5 <= drawn <= 10, f"a running timer draws when its ring or countdown changes, not every frame: {drawn}"
    sim.advance(28800)
    between(sim, "timer_ms", 59000, 60200)
    shot(sim, "33_timer_one_third_gone")

    sim.tap(*RIGHT)  # Pause
    paused = expect(sim, timer_state="paused")["timer_ms"]
    sim.settle(True)
    sim.advance(5000)
    expect(sim, timer_state="paused", timer_ms=paused)
    shot(sim, "34_timer_paused")
    assert_idle(sim, "the paused timer")

    sim.settle(False)
    sim.tap(*RIGHT)  # Resume
    sim.advance(30000)
    expect(sim, timer_state="running")
    between(sim, "timer_ms", paused - 30500, paused - 30000)
    shot(sim, "35_timer_two_thirds_gone")

    sim.tap(*LEFT)  # Cancel
    sim.settle(True)
    sim.advance(300)
    # The wheels are back, and the duration just used leads the recent ones.
    expect(sim, timer_state="idle", timer_picker=90, timer_presets="90,300,600")
    shot(sim, "36_timer_cancelled")
    assert_idle(sim, "the timer's wheels")


def test_timer_presets(sim):
    sim.settle(False)
    sim.tap(199, PRESET_Y)  # the middle one
    expect(sim, timer_state="running", timer_seconds=300, timer_presets="300,90,600")
    sim.advance(1000)
    sim.tap(*LEFT)
    sim.settle(True)
    sim.advance(300)
    expect(sim, timer_state="idle", timer_presets="300,90,600")

    turn(sim, TIMER_HOURS, 2, TIMER_BAND_Y)
    expect(sim, timer_picker=7290)
    sim.settle(False)
    sim.tap(*RIGHT)
    sim.advance(1000)
    expect(sim, timer_state="running", timer_seconds=7290)
    shot(sim, "37_timer_hours")
    sim.tap(*LEFT)
    sim.settle(True)
    sim.advance(300)
    expect(sim, timer_state="idle", timer_presets="7290,300,90")
    shot(sim, "38_timer_recent_durations")


def test_timer_survives_leaving_and_rings(sim):
    turn(sim, TIMER_HOURS, -2, TIMER_BAND_Y)
    turn(sim, TIMER_MINUTES, -1, TIMER_BAND_Y)
    turn(sim, TIMER_SECONDS, -20, TIMER_BAND_Y)
    expect(sim, timer_picker=10)
    sim.settle(False)
    sim.tap(*RIGHT)
    sim.advance(1000)
    sim.request("home")
    sim.advance(1000)
    expect(sim, scene="home", timer_state="running")
    sim.request("open clock")
    sim.advance(600)
    expect(sim, app="clock", clock_tab="timer", timer_state="running")
    between(sim, "timer_ms", 6500, 7600)
    shot(sim, "39_timer_last_seconds")
    sim.advance(8000)
    # The shell rings over the app; the tab is back to its wheels underneath.
    expect(sim, overlay="ringing", timer_state="done")
    shot(sim, "40_timer_ringing_overlay")
    sim.settle(True)
    sim.tap(200, 236)  # the overlay's Stop
    expect(sim, overlay="none", timer_state="idle", timer_picker=10, timer_presets="10,7290,300")
    shot(sim, "41_timer_after_ringing")
    assert_idle(sim, "the timer's wheels")


# ---- Other appearances ------------------------------------------------------


def test_english_and_dark(sim):
    sim.request("set language en")
    sim.request("open clock alarm")
    expect(sim, screen="Alarm", clock_tab="alarm")
    shot(sim, "49_english_alarm_empty")
    add_alarm(sim, 19, 5)
    sim.tap(*ADD)
    set_time(sim, 7, 30)
    for day in DAYS[:5]:
        sim.tap(*day)
    sim.tap(*SAVE)
    expect(sim, clock_alarms="07:30,1,31,1,;19:05,1,0,1,")
    shot(sim, "50_english_alarm_list")
    sim.tap(*EDIT)
    shot(sim, "51_english_alarm_edit_mode")
    sim.tap(*EDIT)
    sim.tap(100, row_y(1))
    shot(sim, "52_english_edit_sheet")
    sim.request("set time_24h false")
    sim.tap(*CANCEL)
    sim.tap(*ADD)
    shot(sim, "53_english_add_sheet_12h")
    sim.tap(*CANCEL)
    shot(sim, "54_english_alarm_list_12h")
    sim.request("set time_24h true")

    sim.tap(*TABS["stopwatch"])
    sim.settle(False)
    sim.tap(*RIGHT)
    for ms in (2300, 1100, 3400):
        sim.advance(ms)
        sim.tap(*LEFT)
    sim.advance(820)
    shot(sim, "55_english_stopwatch")
    sim.tap(*RIGHT)
    sim.tap(*LEFT)
    sim.settle(True)

    sim.tap(*TABS["timer"])
    shot(sim, "56_english_timer_setting")
    sim.settle(False)
    sim.tap(199, PRESET_Y)
    sim.advance(47000)
    shot(sim, "57_english_timer_running")
    sim.request("set appearance 1")
    sim.advance(100)
    shot(sim, "58_dark_timer_running")
    sim.tap(*RIGHT)
    sim.settle(True)
    sim.advance(300)
    sim.tap(*TABS["alarm"])
    shot(sim, "59_dark_alarm_list")
    sim.request("set appearance 0")
    sim.request("set language zh")
    sim.advance(100)


def main():
    shutil.rmtree(SHOTS, ignore_errors=True)
    os.makedirs(SHOTS)
    tests = [test_empty, test_add_alarm, test_add_cancelled, test_more_alarms, test_switch,
             test_edit_alarm, test_delete_alarms, test_alarm_list_follows_the_service,
             test_many_alarms, test_tabs_and_routes, test_stopwatch,
             test_stopwatch_survives_leaving, test_timer_setting, test_timer_run,
             test_timer_presets, test_timer_survives_leaving_and_rings, test_english_and_dark]
    with Sim(os.environ.get("SIM_BINARY")) as sim:  # default: build/host/sim
        sim.request("set autolock 0")  # the scenarios, not the idle timer, decide what is on screen
        for test in tests:
            test(sim)
            print(f"ok   {test.__name__}")
    print(f"{len(tests)} scenarios passed; captures in {os.path.relpath(SHOTS, ROOT)}")


if __name__ == "__main__":
    main()
