#!/usr/bin/env python3
"""Scenario test of the Weather app against the simulator.

    tools/env.sh python3 tests/ui/test_weather.py

The simulator answers Open-Meteo's requests with the recorded replies in
tests/fixtures (Shanghai by IP, taken 2026-12-08 21:00), and its `internet down|up`
and the Control Center's Wi-Fi tile take the network away. Each test asserts on the
app's fields in `state` (prefix wx_) and writes captures to
build/host/shots/weather/. The states with no data at all (first load, no network,
service down) cannot be held in the simulator, which always boots with a forecast;
tests/unit/app_weather_test.cpp drives and captures those.
"""
import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, "tools"))
from simctl import Sim  # noqa: E402

SHOTS = os.path.join(ROOT, "build", "host", "shots", "weather")

SEARCH_ITEM = (374, 38)   # right bar button
BACK_BUTTON = (24, 38)
HOUR_STRIP_Y = 183        # the hourly card spans y = 138..228
CC_WIFI = (190, 42)       # Control Center tile

# The Cities screen: the search field, then the list.
SEARCH_FIELD = (200, 78)
ROW_MY_LOCATION = (200, 128)
ROW_SAVED_CITY = (200, 168)

# Keyboard of the full-screen text entry (see tests/ui/test_controls.py).
KEY_ROWS = [138, 182, 226, 270]
LETTERS = {}
for _row, (_keys, _x0) in enumerate([("qwertyuiop", 20), ("asdfghjkl", 40), ("zxcvbnm", 80)]):
    for _i, _ch in enumerate(_keys):
        LETTERS[_ch] = (_x0 + 40 * _i, KEY_ROWS[_row])
RETURN = (350, KEY_ROWS[3])
CANCEL = (36, 38)


def shot(sim, name):
    return sim.shot(os.path.join(SHOTS, name + ".png"))


def expect(sim, **want):
    state = sim.state()
    for key, value in want.items():
        assert state[key] == value, f"{key}: expected {value!r}, got {state[key]!r}"
    return state


def type_text(sim, text):
    for ch in text:
        sim.tap(*LETTERS[ch])


def search(sim, text):
    sim.tap(*SEARCH_FIELD)
    expect(sim, overlay="modal")
    type_text(sim, text)
    sim.tap(*RETURN)
    sim.advance(600)


def toggle_wifi(sim):
    sim.request("cc")
    sim.tap(*CC_WIFI)
    sim.request("cc")
    sim.advance(1500)  # time to join when it comes back on


def test_opens_with_forecast(sim):
    sim.request("set autolock 0")  # the scenario waits out minutes and hours inside the app
    sim.request("open weather")
    expect(sim, app="weather", screen="上海", depth=1, wx_mode="content", wx_place="上海", wx_auto=True,
           wx_notice="", wx_temp="24°", wx_scroll=0, wx_hour_scroll=0, wx_refreshing=False)
    shot(sim, "main")


def test_idle_draws_nothing(sim):
    sim.advance(500)
    sim.perf(reset=True)
    sim.advance(5000)
    assert sim.perf()["frames"] == 0, "an idle forecast must not draw or present"


def test_hourly_strip(sim):
    # 24 hours and the sunrise and the sunset among them.
    expect(sim, wx_hour_cells=26)
    sim.drag(330, HOUR_STRIP_Y, 80, HOUR_STRIP_Y)
    # The finger's travel, less the few pixels before a touch becomes a drag.
    assert 230 <= expect(sim, wx_scroll=0)["wx_hour_scroll"] <= 250
    shot(sim, "hourly_sunrise")
    sim.swipe(330, HOUR_STRIP_Y, 60, HOUR_STRIP_Y, 150)
    sim.swipe(330, HOUR_STRIP_Y, 60, HOUR_STRIP_Y, 150)
    sim.advance(2000)
    # 26 columns of 50 and 4 px at each end, in a 374 px window.
    expect(sim, wx_hour_scroll=26 * 50 + 8 - 374, wx_scroll=0)
    shot(sim, "hourly_end")
    # A vertical drag that starts on the strip moves the page, not the strip.
    sim.drag(200, HOUR_STRIP_Y, 200, HOUR_STRIP_Y - 80)
    state = expect(sim, wx_hour_scroll=26 * 50 + 8 - 374)
    assert 60 <= state["wx_scroll"] <= 80, state["wx_scroll"]
    sim.drag(200, 100, 200, 260)
    sim.advance(1500)
    sim.swipe(80, HOUR_STRIP_Y, 330, HOUR_STRIP_Y, 150)
    sim.swipe(80, HOUR_STRIP_Y, 330, HOUR_STRIP_Y, 150)
    sim.advance(2000)
    expect(sim, wx_hour_scroll=0)


def test_scroll(sim):
    expect(sim, wx_scroll=0)
    sim.drag(200, 270, 200, 96)
    assert 155 <= expect(sim, wx_refreshing=False)["wx_scroll"] <= 174
    shot(sim, "daily")
    sim.drag(200, 270, 200, 60)
    shot(sim, "air_quality")
    for _ in range(3):
        sim.swipe(200, 260, 200, 60, 150)
    sim.advance(2500)
    bottom = sim.state()["wx_scroll"]
    shot(sim, "details")
    sim.swipe(200, 260, 200, 60, 150)
    sim.advance(2500)
    assert sim.state()["wx_scroll"] == bottom, "the page rests at its end"
    for _ in range(4):
        sim.swipe(200, 80, 200, 280, 150)
    sim.advance(2500)
    expect(sim, wx_scroll=0, wx_refreshing=False)


def test_pull_to_refresh(sim):
    sim.touch("down", 200, 80)
    for y in range(100, 261, 20):
        sim.touch("move", 200, y)
    assert sim.state()["wx_scroll"] < -52
    shot(sim, "pull_held")
    sim.settle(False)
    sim.touch("up", 200, 260)
    sim.advance(200)
    expect(sim, wx_refreshing=True)
    shot(sim, "refreshing")
    sim.settle(True)
    sim.advance(2000)
    expect(sim, wx_refreshing=False, wx_scroll=0, wx_mode="content", wx_notice="")
    # A pull short of the threshold refreshes nothing.
    sim.drag(200, 80, 200, 130)
    sim.advance(1000)
    expect(sim, wx_refreshing=False, wx_scroll=0)


def test_search_and_choose(sim):
    sim.tap(*SEARCH_ITEM)
    expect(sim, screen="城市", depth=2, wx_search="idle", wx_results=0)
    shot(sim, "cities")

    sim.tap(*SEARCH_FIELD)
    expect(sim, overlay="modal")
    type_text(sim, "shenzhen")
    shot(sim, "search_entry")
    sim.tap(*RETURN)
    sim.advance(600)
    expect(sim, overlay="none", wx_search="results", wx_query="shenzhen", wx_results=8)
    shot(sim, "search_results")
    sim.drag(200, 260, 200, 120)
    shot(sim, "search_results_scrolled")
    sim.drag(200, 120, 200, 260)
    sim.advance(1000)

    # Cancelling the entry keeps the results.
    sim.tap(*SEARCH_FIELD)
    sim.tap(*CANCEL)
    sim.advance(600)
    expect(sim, overlay="none", wx_search="results", wx_query="shenzhen")

    sim.tap(200, 205)  # the first result: 深圳, 广东
    sim.advance(600)
    expect(sim, screen="深圳", depth=1, wx_place="深圳", wx_auto=False, wx_mode="content")
    assert sim.request("get wx_city") == "OK 深圳"
    shot(sim, "main_chosen_city")


def test_saved_city_and_my_location(sim):
    sim.tap(*SEARCH_ITEM)
    expect(sim, screen="城市", depth=2, wx_search="idle")
    shot(sim, "cities_saved")
    sim.tap(*ROW_MY_LOCATION)
    sim.advance(600)
    expect(sim, screen="上海", depth=1, wx_place="上海", wx_auto=True)
    # The chosen city stays in the list, one tap away.
    sim.tap(*SEARCH_ITEM)
    shot(sim, "cities_automatic")
    sim.tap(*ROW_SAVED_CITY)
    sim.advance(600)
    expect(sim, screen="深圳", depth=1, wx_auto=False)
    sim.tap(*SEARCH_ITEM)
    sim.tap(*BACK_BUTTON)
    sim.advance(600)
    expect(sim, screen="深圳", depth=1, wx_auto=False)
    sim.tap(*SEARCH_ITEM)
    sim.tap(*ROW_MY_LOCATION)
    sim.advance(600)
    expect(sim, wx_place="上海", wx_auto=True)


def test_search_without_results_or_network(sim):
    sim.tap(*SEARCH_ITEM)
    search(sim, "zzz")
    expect(sim, wx_search="empty", wx_query="zzz", wx_results=0)
    shot(sim, "search_empty")

    sim.request("internet down")
    search(sim, "")  # the field keeps the last query: search it again
    expect(sim, wx_search="failed", wx_results=0)
    shot(sim, "search_failed")
    sim.request("internet up")
    sim.tap(200, 245)  # "tap to retry"
    sim.advance(600)
    expect(sim, wx_search="empty")
    sim.tap(*BACK_BUTTON)
    sim.advance(600)
    expect(sim, depth=1, wx_place="上海")


def test_offline_and_stale(sim):
    toggle_wifi(sim)
    state = expect(sim, wx_mode="content", wx_place="上海")
    assert state["wx_notice"].startswith("无网络 · "), state["wx_notice"]
    sim.advance(5 * 60 * 1000)
    first = sim.state()["wx_notice"]
    assert first.endswith("分钟前更新"), first
    shot(sim, "offline")
    # The age counts on while the screen stays open.
    sim.advance(60 * 1000)
    assert sim.state()["wx_notice"] != first
    # Pulling to refresh without a network gives up at once.
    sim.drag(200, 80, 200, 260)
    sim.advance(1500)
    expect(sim, wx_refreshing=False, wx_scroll=0)
    sim.advance(3 * 60 * 60 * 1000)
    assert sim.state()["wx_notice"] == "无网络 · 3 小时前更新", sim.state()["wx_notice"]
    shot(sim, "offline_stale")
    toggle_wifi(sim)
    expect(sim, wx_notice="", wx_mode="content")


def test_failed_refresh(sim):
    sim.request("internet down")
    sim.drag(200, 80, 200, 260)
    sim.advance(1500)
    state = expect(sim, wx_mode="content", wx_refreshing=False)
    assert state["wx_notice"].startswith("更新失败 · "), state["wx_notice"]
    shot(sim, "update_failed")
    sim.request("internet up")
    sim.drag(200, 80, 200, 260)
    sim.advance(1500)
    expect(sim, wx_notice="", wx_refreshing=False)


def test_units(sim):
    sim.request("set fahrenheit true")
    sim.advance(300)
    expect(sim, wx_temp="76°")
    shot(sim, "main_fahrenheit")
    sim.request("set fahrenheit false")
    sim.request("set time_24h false")
    sim.advance(300)
    shot(sim, "main_12h")
    sim.request("set time_24h true")
    sim.advance(300)
    expect(sim, wx_temp="24°")


def test_dark(sim):
    sim.request("set appearance 1")
    sim.advance(300)
    assert sim.state()["dark"]
    shot(sim, "main_dark")
    sim.request("set appearance 0")
    sim.advance(300)


def test_english(sim):
    sim.request("set language en")
    sim.advance(600)
    expect(sim, app="weather", wx_mode="content", wx_notice="")
    shot(sim, "main_en")
    sim.drag(200, 270, 200, 96)
    shot(sim, "daily_en")
    for _ in range(3):
        sim.swipe(200, 260, 200, 60, 150)
    sim.advance(2500)
    shot(sim, "details_en")
    sim.tap(*SEARCH_ITEM)
    expect(sim, screen="Cities", depth=2)
    search(sim, "paris")
    expect(sim, wx_search="results", wx_query="paris")
    shot(sim, "search_results_en")
    sim.tap(*BACK_BUTTON)
    sim.advance(600)
    sim.request("set language zh")
    sim.advance(600)


def main():
    # The unit test's captures of the states without data (state_*.png) stay.
    for name in os.listdir(SHOTS) if os.path.isdir(SHOTS) else []:
        if not name.startswith("state_"):
            os.remove(os.path.join(SHOTS, name))
    tests = [test_opens_with_forecast, test_idle_draws_nothing, test_hourly_strip, test_scroll,
             test_pull_to_refresh, test_search_and_choose, test_saved_city_and_my_location,
             test_search_without_results_or_network, test_offline_and_stale, test_failed_refresh, test_units,
             test_dark, test_english]
    with Sim() as sim:
        for test in tests:
            test(sim)
            print(f"ok   {test.__name__}")
    print(f"{len(tests)} tests passed; captures in {os.path.relpath(SHOTS, ROOT)}")


if __name__ == "__main__":
    main()
