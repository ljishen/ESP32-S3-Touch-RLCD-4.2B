#!/usr/bin/env python3
"""Scenario test of the Calendar app against the simulator.

    tools/env.sh python3 tests/ui/test_calendar.py

The simulator's date is Tuesday 2026-12-08. Each test drives the app with taps and
swipes, asserts on its fields in `state` (prefix cal_), and writes captures to
build/host/shots/calendar/ for review.
"""
import os
import shutil
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, "tools"))
from simctl import Sim  # noqa: E402

SHOTS = os.path.join(ROOT, "build", "host", "shots", "calendar")

# Header 20..51, weekday names to 64, then the grid: 204 px in 4 to 6 rows of seven
# 54 px columns starting at x = 11.
MONTH_TITLE = (70, 36)
TODAY_BUTTON = (356, 36)
GRID_TOP = 64
GRID_HEIGHT = 204
# The jump sheet: year and month wheels with the selection at y = 161, 30 px rows.
YEAR_WHEEL = (164, 161)
MONTH_WHEEL = (248, 161)
GO_BUTTON = (200, 264)


def cell(weeks, row, column):
    """Centre of the day circle in a grid cell of a month with `weeks` rows."""
    return 11 + 54 * column + 27, GRID_TOP + (GRID_HEIGHT // weeks) * row + 14


def shot(sim, name):
    return sim.shot(os.path.join(SHOTS, name + ".png"))


def expect(sim, **want):
    state = sim.state()
    for key, value in want.items():
        assert state[key] == value, f"{key}: expected {value!r}, got {state[key]!r}"
    return state


def test_opens_on_today(sim):
    sim.request("open calendar")
    state = expect(sim, app="calendar", screen="2026年12月", depth=1, cal_year=2026, cal_month=12,
                   cal_weeks=5, cal_today="2026-12-08", cal_selected="2026-12-08", cal_sliding=False)
    assert state["cal_detail"] == "丙午马年 十月三十", state["cal_detail"]
    shot(sim, "month")


def test_idle_draws_nothing(sim):
    sim.advance(500)
    sim.perf(reset=True)
    sim.advance(5000)
    assert sim.perf()["frames"] == 0, "an idle calendar must not draw or present"


def test_select_days(sim):
    sim.tap(*cell(5, 3, 1))  # Tuesday the 22nd, the winter solstice
    state = expect(sim, cal_selected="2026-12-22", cal_month=12)
    assert "冬至" in state["cal_detail"], state["cal_detail"]
    shot(sim, "selected_solar_term")
    sim.tap(*cell(5, 3, 4))  # Christmas: a festival
    assert "圣诞" in expect(sim, cal_selected="2026-12-25")["cal_detail"]
    # The weekday names and the detail line are not days.
    sim.tap(200, 58)
    sim.tap(200, 278)
    expect(sim, cal_selected="2026-12-25", cal_month=12, overlay="none")


def test_neighbouring_month_day(sim):
    """A small day of the next month at the end of the grid goes there and selects it."""
    sim.tap(*cell(5, 4, 4))  # January 1 in the last row of December
    state = expect(sim, screen="2027年1月", cal_year=2027, cal_month=1, cal_selected="2027-01-01")
    assert "元旦" in state["cal_detail"], state["cal_detail"]
    shot(sim, "neighbouring_day")
    sim.tap(*cell(5, 0, 1))  # December 29 in the first row of January
    expect(sim, cal_year=2026, cal_month=12, cal_selected="2026-12-29")


def test_today_button(sim):
    sim.tap(*TODAY_BUTTON)  # same month: only the selection returns
    expect(sim, cal_month=12, cal_selected="2026-12-08")
    sim.swipe(300, 160, 80, 160)
    sim.swipe(300, 160, 80, 160)
    expect(sim, screen="2027年2月", cal_year=2027, cal_month=2, cal_selected="2027-02-01", cal_weeks=4)
    shot(sim, "four_weeks")
    # The way back is a page slide; catch it half way.
    sim.settle(False)
    sim.touch("down", *TODAY_BUTTON)
    sim.touch("up", *TODAY_BUTTON)
    sim.advance(100)
    expect(sim, cal_month=12, cal_sliding=True)
    shot(sim, "today_sliding")
    sim.settle(True)
    sim.advance(600)
    expect(sim, screen="2026年12月", cal_year=2026, cal_month=12, cal_selected="2026-12-08", cal_sliding=False)


def test_swipe_months(sim):
    sim.swipe(300, 160, 80, 160)
    expect(sim, cal_year=2027, cal_month=1, cal_selected="2027-01-01", cal_sliding=False)
    sim.swipe(80, 160, 300, 160)
    sim.swipe(80, 160, 300, 160)
    # November 2026 starts on a Sunday: six rows.
    expect(sim, screen="2026年11月", cal_year=2026, cal_month=11, cal_weeks=6, cal_selected="2026-11-01")
    shot(sim, "six_weeks")
    sim.tap(*cell(6, 5, 0))  # the 30th, alone in the sixth row
    expect(sim, cal_selected="2026-11-30", cal_month=11)
    shot(sim, "six_weeks_last_row")

    # A short, slow drag follows the finger and falls back.
    sim.touch("down", 250, 160)
    sim.touch("move", 230, 160)
    sim.touch("move", 190, 160)
    expect(sim, cal_sliding=True, cal_month=11)
    shot(sim, "dragging")
    sim.touch("up", 190, 160)
    sim.advance(600)
    expect(sim, cal_month=11, cal_selected="2026-11-30", cal_sliding=False)
    # A vertical swipe is not a month change.
    sim.swipe(200, 100, 200, 240)
    expect(sim, cal_month=11)
    # A slide in flight does not hold up the next swipe.
    sim.settle(False)
    sim.swipe(300, 160, 80, 160)
    sim.swipe(300, 160, 80, 160)
    sim.settle(True)
    sim.advance(600)
    expect(sim, cal_year=2027, cal_month=1, cal_sliding=False)
    sim.tap(*TODAY_BUTTON)
    expect(sim, cal_month=12, cal_selected="2026-12-08")


def test_catch_slide(sim):
    # A month sliding in can be caught and pulled back: the finger takes the
    # page where it is, and the month sliding out keeps the day picked in it.
    sim.tap(*cell(5, 3, 1))  # the 22nd
    expect(sim, cal_selected="2026-12-22")
    sim.settle(False)
    sim.swipe(300, 160, 240, 160, 80)  # a short flick to January: most of the slide is left
    sim.touch("down", 200, 160)
    expect(sim, cal_year=2027, cal_month=1, cal_sliding=True)
    sim.touch("move", 230, 160)
    sim.touch("move", 300, 160)
    sim.advance(200)
    sim.touch("move", 301, 160)
    sim.touch("up", 301, 160)
    sim.settle(True)
    sim.advance(600)
    expect(sim, cal_year=2026, cal_month=12, cal_selected="2026-12-22", cal_sliding=False)

    # Caught, a flick toward the month coming in takes it there, even with the
    # page still mostly on December's side; not a month further, which is not drawn.
    sim.settle(False)
    sim.swipe(300, 160, 240, 160, 80)
    sim.swipe(200, 160, 150, 160, 40)  # its touch catches the page
    sim.settle(True)
    sim.advance(600)
    expect(sim, cal_year=2027, cal_month=1, cal_sliding=False)
    sim.tap(*TODAY_BUTTON)
    expect(sim, cal_month=12, cal_selected="2026-12-08")

    # Caught by a tap while less than half of December shows, it goes on to
    # January: the month that shows more.
    sim.settle(False)
    sim.swipe(300, 160, 80, 160)
    sim.tap(200, 160)
    sim.settle(True)
    sim.advance(600)
    expect(sim, cal_year=2027, cal_month=1, cal_selected="2027-01-01", cal_sliding=False)
    sim.tap(*TODAY_BUTTON)
    expect(sim, cal_month=12, cal_selected="2026-12-08")

    # Near the end of a slide the page looks landed: a tap there picks its day.
    sim.settle(False)
    sim.swipe(300, 160, 80, 160)
    sim.advance(210)  # a few pixels from rest
    sim.tap(*cell(5, 3, 1))
    sim.settle(True)
    expect(sim, cal_month=1, cal_selected="2027-01-19")
    sim.tap(*TODAY_BUTTON)
    expect(sim, cal_month=12, cal_selected="2026-12-08")


def test_catch_at_the_end(sim):
    # Past the last month the page follows the finger rubber-banded (ui::paging).
    # Caught while it springs back, it stays where it is under the finger: the
    # pull it shows is not damped a second time.
    sim.tap(*MONTH_TITLE)
    for _ in range(12):  # flicks toward the last year; the wheel stops there
        sim.swipe(YEAR_WHEEL[0], YEAR_WHEEL[1] + 60, YEAR_WHEEL[0], YEAR_WHEEL[1] - 90, 60)
    sim.drag(MONTH_WHEEL[0], MONTH_WHEEL[1], MONTH_WHEEL[0], MONTH_WHEEL[1] - 360)  # to December
    sim.tap(*GO_BUTTON)
    sim.advance(600)
    expect(sim, overlay="none", cal_year=2099, cal_month=12)
    sim.settle(False)
    sim.touch("down", 300, 160)
    for x in range(280, 100, -20):
        sim.touch("move", x, 160)
        sim.advance(16)
    sim.touch("up", 100, 160)
    sim.advance(20)  # springing back, still some 20 px off
    sim.touch("down", 150, 160)
    sim.advance(16)
    caught = sim.frame()
    sim.touch("move", 150, 161)  # no travel along the page: banded once, it stays put
    sim.advance(16)
    assert sim.frame() == caught, "the page jumped when the finger first moved"
    sim.touch("up", 150, 161)
    sim.settle(True)
    sim.advance(600)
    expect(sim, cal_year=2099, cal_month=12, cal_sliding=False)
    sim.tap(*TODAY_BUTTON)
    expect(sim, cal_year=2026, cal_month=12, cal_selected="2026-12-08")


def test_jump(sim):
    sim.tap(*MONTH_TITLE)
    expect(sim, overlay="modal", cal_month=12)
    shot(sim, "jump_sheet")
    sim.drag(YEAR_WHEEL[0], YEAR_WHEEL[1], YEAR_WHEEL[0], YEAR_WHEEL[1] - 60)    # two years on
    sim.drag(MONTH_WHEEL[0], MONTH_WHEEL[1], MONTH_WHEEL[0], MONTH_WHEEL[1] + 150)  # five months back
    shot(sim, "jump_sheet_turned")
    sim.tap(*GO_BUTTON)
    sim.advance(600)
    # 2028-07-01: a leap month has just ended, 闰五月 runs to July 21.
    state = expect(sim, overlay="none", screen="2028年7月", cal_year=2028, cal_month=7, cal_selected="2028-07-01")
    assert "闰五月" in state["cal_detail"], state["cal_detail"]
    shot(sim, "jumped_leap_month")

    # Dismissing the sheet changes nothing.
    sim.tap(*MONTH_TITLE)
    expect(sim, overlay="modal")
    sim.tap(200, 40)
    sim.advance(600)
    expect(sim, overlay="none", cal_year=2028, cal_month=7)
    sim.tap(*TODAY_BUTTON)
    expect(sim, cal_year=2026, cal_month=12, cal_selected="2026-12-08")


def test_midnight(sim):
    """The date rolls over while the calendar is open: today and the selection follow."""
    sim.tap(*cell(5, 2, 0))
    sim.tap(*TODAY_BUTTON)
    expect(sim, cal_today="2026-12-08", cal_selected="2026-12-08")
    sim.request("set autolock 0")  # stay in the app instead of going to StandBy
    sim.advance((2 * 60 + 20) * 60 * 1000)  # from 21:41 to past midnight
    state = expect(sim, cal_today="2026-12-09", cal_selected="2026-12-09", cal_month=12)
    assert state["cal_detail"] == "丙午马年 冬月初一", state["cal_detail"]
    shot(sim, "after_midnight")


def test_dark(sim):
    sim.request("set appearance 1")
    sim.advance(300)
    assert sim.state()["dark"]
    shot(sim, "month_dark")
    sim.request("set appearance 0")
    sim.advance(300)


def test_english(sim):
    sim.request("set language en")
    sim.advance(600)
    state = expect(sim, app="calendar", screen="December 2026", cal_selected="2026-12-08")
    assert state["cal_detail"] == "Month 10 Day 30 · Bingwu Horse", state["cal_detail"]
    shot(sim, "month_en")
    sim.tap(*cell(5, 3, 1))
    assert "Winter Solstice" in sim.state()["cal_detail"]
    shot(sim, "selected_solar_term_en")
    sim.swipe(80, 160, 300, 160)
    expect(sim, screen="November 2026", cal_weeks=6)
    shot(sim, "six_weeks_en")
    sim.tap(*MONTH_TITLE)
    expect(sim, overlay="modal")
    shot(sim, "jump_sheet_en")
    sim.tap(200, 40)
    sim.advance(600)
    sim.request("set language zh")
    sim.advance(600)


def main():
    shutil.rmtree(SHOTS, ignore_errors=True)
    tests = [test_opens_on_today, test_idle_draws_nothing, test_select_days, test_neighbouring_month_day,
             test_today_button, test_swipe_months, test_catch_slide, test_catch_at_the_end, test_jump, test_dark,
             test_english, test_midnight]
    with Sim() as sim:
        for test in tests:
            test(sim)
            print(f"ok   {test.__name__}")
    print(f"{len(tests)} tests passed; captures in {os.path.relpath(SHOTS, ROOT)}")


if __name__ == "__main__":
    main()
