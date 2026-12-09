#!/usr/bin/env python3
"""Scenario test of the UI toolkit against the simulator's demo scene.

    tools/env.sh python3 tests/ui/test_toolkit.py

Drives taps and swipes through the console, asserts on `state`, and writes frame
captures (including mid-transition frames) to build/host/shots/ for review.
"""
import os
import shutil
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, "tools"))
from simctl import Sim  # noqa: E402

SHOTS = os.path.join(ROOT, "build", "host", "shots")

# Demo layout: status bar 0..20, navigation bar 20..56, large title 56..96, then
# the first card with rows Article, Pages, Sheet from y = 120, 40 px each.
ROW_ARTICLE = (200, 140)
ROW_PAGES = (200, 180)
ROW_SHEET = (200, 220)
BACK_BUTTON = (24, 38)


def shot(sim, name):
    return sim.shot(os.path.join(SHOTS, name + ".png"))


def record(sim, name, ms):
    directory = os.path.join(SHOTS, name)
    shutil.rmtree(directory, ignore_errors=True)
    sim.record(directory, ms)


def expect(state, **want):
    for key, value in want.items():
        assert state[key] == value, f"{key}: expected {value!r}, got {state[key]!r} in {state}"


def test_console(sim):
    assert sim.ping().startswith("v")
    assert len(sim.frame()) == 15000  # base64 `shot`, checksum verified
    try:
        sim.request("frobnicate")
    except RuntimeError as error:
        assert "unknown command" in str(error)
    else:
        raise AssertionError("an unknown command must answer ERR")


def test_idle_draws_nothing(sim):
    sim.advance(200)
    sim.perf(reset=True)
    sim.advance(1000)
    assert sim.perf()["frames"] == 0, "an idle screen must not draw or present"


def test_push_pop(sim):
    expect(sim.state(), depth=1, screen="Toolkit", scroll=0, modals=0, animating=False)
    shot(sim, "01_list")

    record(sim, "push", 500)
    sim.tap(*ROW_ARTICLE)
    expect(sim.state(), depth=2, screen="Article", transitioning=False, scroll=0)
    shot(sim, "02_article")

    sim.swipe(200, 250, 200, 150)
    state = sim.state()
    assert state["scroll"] > 100, state
    shot(sim, "03_article_scrolled")

    record(sim, "pop", 500)
    sim.tap(*BACK_BUTTON)
    expect(sim.state(), depth=1, screen="Toolkit", transitioning=False)

    # The bar title appears as the large title scrolls under the bar.
    sim.tap(*ROW_ARTICLE)
    record(sim, "collapse", 700)
    sim.drag(200, 250, 200, 190, 300)
    scrolled = sim.state()["scroll"]
    assert 45 <= scrolled <= 52, scrolled  # 60 px of travel less the 8 px slop
    sim.tap(*BACK_BUTTON)
    expect(sim.state(), depth=1)


def test_edge_swipe(sim):
    sim.tap(*ROW_ARTICLE)
    expect(sim.state(), depth=2)

    # A slow drag that stops short of half way falls back.
    sim.drag(3, 150, 120, 150, 300)
    expect(sim.state(), depth=2, transitioning=False)

    # Held mid-swipe: both screens are on show.
    sim.touch("down", 3, 150)
    for x in range(20, 180, 20):
        sim.touch("move", x, 150)
    state = sim.state()
    expect(state, transitioning=True, touched=True)
    shot(sim, "04_edge_swipe_held")
    sim.touch("move", 240, 150)
    sim.advance(200)
    sim.touch("up", 240, 150)
    sim.advance(400)
    expect(sim.state(), depth=1, transitioning=False)

    # A quick flick from the edge completes it too.
    sim.tap(*ROW_ARTICLE)
    record(sim, "edge_flick", 500)
    sim.swipe(3, 150, 110, 150, 120)
    expect(sim.state(), depth=1, transitioning=False)

    # A vertical drag that starts at the edge scrolls instead.
    sim.drag(5, 250, 5, 200, 200)
    state = sim.state()
    expect(state, depth=1)
    assert 35 <= state["scroll"] <= 42, state
    sim.drag(5, 150, 5, 250, 200)
    expect(sim.state(), scroll=0)


def test_scrolling(sim):
    record(sim, "scroll", 600)
    sim.swipe(200, 250, 200, 130, 200)
    coasted = sim.state()["scroll"]
    assert coasted > 180, f"a flick must coast beyond its 120 px of travel, got {coasted}"
    shot(sim, "05_list_scrolled")

    for _ in range(6):
        sim.swipe(200, 250, 200, 80, 150)
    end = sim.state()["scroll"]
    sim.swipe(200, 250, 200, 80, 150)
    expect(sim.state(), scroll=end)  # bounced and came back exactly to the end
    shot(sim, "06_list_end")

    # Rubber band at the end, held.
    sim.touch("down", 200, 250)
    for y in range(240, 90, -15):
        sim.touch("move", 200, y)
    held = sim.state()["scroll"]
    assert end < held < end + 100, (end, held)
    shot(sim, "07_rubber_band_held")
    sim.advance(200)
    sim.touch("up", 200, 100)
    sim.advance(1000)
    expect(sim.state(), scroll=end, animating=False)

    # Back to the top with flicks too short to pull the refresh open.
    for _ in range(8):
        sim.swipe(200, 100, 200, 190, 100)
    expect(sim.state(), scroll=0, refreshes=0)


def test_pull_to_refresh(sim):
    sim.drag(200, 110, 200, 150, 200)  # a short pull does nothing
    expect(sim.state(), scroll=0, refreshes=0)

    sim.touch("down", 200, 100)
    for y in range(115, 295, 15):
        sim.touch("move", 200, y)
    shot(sim, "08_pull_held")
    sim.advance(200)
    sim.settle(False)  # the spinner turns until the refresh ends
    sim.touch("up", 200, 280)
    sim.advance(600)
    expect(sim.state(), refreshes=1, refreshing=True, scroll=-52)
    shot(sim, "09_refreshing")
    sim.settle(True)
    sim.advance(1500)
    expect(sim.state(), refreshing=False, scroll=0)


def test_sheet(sim):
    record(sim, "sheet_rise", 500)
    sim.tap(*ROW_SHEET)
    expect(sim.state(), modals=1, animating=False)
    shot(sim, "10_sheet")

    sim.tap(200, 200)  # inside the sheet: stays
    expect(sim.state(), modals=1)
    sim.drag(200, 118, 200, 150, 250)  # 32 px of 190: springs back
    expect(sim.state(), modals=1)

    sim.touch("down", 200, 118)
    for y in range(128, 178, 10):
        sim.touch("move", 200, y)
    shot(sim, "11_sheet_dragged")
    sim.touch("up", 200, 168)
    sim.advance(600)
    expect(sim.state(), modals=1)

    record(sim, "sheet_dismiss", 500)
    sim.drag(200, 118, 200, 200, 250)  # past 30 %
    expect(sim.state(), modals=0, depth=1)

    sim.tap(*ROW_SHEET)
    sim.swipe(200, 118, 200, 160, 80)  # a flick
    expect(sim.state(), modals=0)

    sim.tap(*ROW_SHEET)
    sim.tap(200, 60)  # the backdrop
    expect(sim.state(), modals=0)

    sim.tap(*ROW_SHEET)
    sim.tap(200, 260)  # Done
    expect(sim.state(), modals=0)

    # From a bar button, over a pushed screen.
    sim.tap(*ROW_ARTICLE)
    sim.tap(376, 38)
    expect(sim.state(), modals=1, depth=2)
    shot(sim, "12_sheet_over_article")
    sim.drag(3, 150, 300, 150, 200)  # the edge swipe is off while a modal is up
    expect(sim.state(), depth=2)
    sim.tap(200, 60)
    sim.tap(*BACK_BUTTON)
    expect(sim.state(), modals=0, depth=1)


def test_pager(sim):
    sim.tap(*ROW_PAGES)
    expect(sim.state(), depth=2, screen="Pages", page=0)
    shot(sim, "13_pager")
    record(sim, "page_turn", 500)
    sim.swipe(300, 180, 200, 180, 120)
    expect(sim.state(), page=1)
    sim.drag(300, 180, 180, 180, 300)  # less than half a page, slowly
    expect(sim.state(), page=1)
    sim.swipe(300, 180, 200, 180, 120)
    sim.swipe(300, 180, 200, 180, 120)  # already on the last page
    expect(sim.state(), page=2)
    shot(sim, "14_pager_last")
    sim.swipe(100, 180, 200, 180, 120)
    expect(sim.state(), page=1)
    sim.tap(*BACK_BUTTON)
    expect(sim.state(), depth=1, page=-1)


def test_draw_time(sim):
    sim.perf(reset=True)
    for _ in range(3):
        sim.swipe(200, 250, 200, 120, 200)
        sim.swipe(200, 120, 200, 250, 200)
    perf = sim.perf()
    assert perf["frames"] > 50, perf
    print(f"list screen: {perf['frames']} frames, draw avg {perf['draw_avg_us']} us, "
          f"max {perf['draw_max_us']} us, present avg {perf['present_avg_us']} us")
    for _ in range(4):
        sim.swipe(200, 100, 200, 190, 100)
    expect(sim.state(), scroll=0)


def main():
    os.makedirs(SHOTS, exist_ok=True)
    tests = [test_console, test_idle_draws_nothing, test_push_pop, test_edge_swipe, test_scrolling,
             test_pull_to_refresh, test_sheet, test_pager, test_draw_time]
    with Sim(args=["--demo"]) as sim:
        for test in tests:
            test(sim)
            print(f"ok  {test.__name__}")
    print(f"shots in {SHOTS}")


if __name__ == "__main__":
    main()
