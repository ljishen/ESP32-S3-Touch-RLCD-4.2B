#!/usr/bin/env python3
"""Scenario test of the Home (indoor climate) app against the simulator.

    tools/env.sh python3 tests/ui/test_home.py

A first simulator shows the app on a device that has just been switched on (no
history yet). A second one lives through a week first: the console command
`room T H` sets what the sensor reads and virtual time does the rest. The tests
assert on the app's fields in `state` (prefix home_) and write captures to
build/host/shots/home/ for review.
"""
import math
import os
import shutil
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, "tools"))
from simctl import Sim  # noqa: E402

SHOTS = os.path.join(ROOT, "build", "host", "shots", "home")

# The range control sits under the reading: two segments across the screen.
DAY = (106, 223)
WEEK = (294, 223)
SLOT_MS = 600 * 1000    # the history keeps one point per ten minutes
SAMPLE_MS = 60 * 1000   # the sensor is read once a minute


def shot(sim, name):
    return sim.shot(os.path.join(SHOTS, name + ".png"))


def expect(sim, **want):
    state = sim.state()
    for key, value in want.items():
        assert state.get(key) == value, f"{key}: expected {value!r}, got {state.get(key)!r}"
    return state


def idle_frames(sim, ms=5000):
    sim.perf(reset=True)
    sim.advance(ms)
    return sim.perf()["frames"]


def room(sim, temperature, humidity):
    """Changes the room and waits for the next reading."""
    sim.request(f"room {temperature} {humidity}")
    sim.advance(SAMPLE_MS)


def live_a_week(sim):
    """Seven days of a room that is warm in the afternoon and damp at night. The
    sensor fails for twelve hours of the third day, which leaves a gap."""
    slots = 7 * 144
    for slot in range(slots):
        hours = slot / 6.0
        day = math.sin((hours - 9) / 24 * 2 * math.pi)
        temperature = 22.5 + 2.6 * day + 0.8 * math.sin(hours / 53) + 0.05 * math.sin(slot * 1.7)
        humidity = 52 - 9 * day + 5 * math.sin(hours / 31) + 0.2 * math.sin(slot * 2.3)
        if 2 * 144 + 30 <= slot < 2 * 144 + 100:
            sim.request("room off")
        else:
            sim.request(f"room {temperature:.2f} {humidity:.1f}")
        sim.advance(SLOT_MS)
    sim.request("room 23.4 46")
    sim.advance(SAMPLE_MS)


def test_first_hour():
    with Sim() as sim:
        sim.request("open home")
        state = expect(sim, app="home", screen="家居", depth=1, home_temperature="23.4°", home_humidity="46%",
                       home_comfort="舒适", home_note="温度和湿度都合适", home_range="day",
                       home_history="collecting", home_scroll=0)
        assert state["home_samples"] < 3
        shot(sim, "new")
        assert idle_frames(sim) == 0, "the screen redraws while idle"
        sim.swipe(200, 250, 200, 40)
        assert sim.state()["home_scroll"] > 150
        shot(sim, "new_collecting")
        sim.swipe(200, 80, 200, 280)
        sim.swipe(200, 80, 200, 280)
        sim.tap(*WEEK)
        expect(sim, home_range="week", home_history="collecting", home_scroll=0)
        sim.swipe(200, 250, 200, 40)
        shot(sim, "new_collecting_week")
        sim.swipe(200, 80, 200, 280)
        sim.swipe(200, 80, 200, 280)
        sim.tap(*DAY)
        # Half an hour later there are three points and the curve begins.
        sim.request("set autolock 0")
        sim.advance(3 * SLOT_MS)
        state = expect(sim, scene="app", home_history="chart")
        assert 3 <= state["home_samples"] <= 4, state["home_samples"]
        assert state["home_temperature_range"] == "最低 23.4°  最高 23.4°", state["home_temperature_range"]
        sim.drag(200, 260, 200, 60)
        shot(sim, "half_hour")


def test_reading(sim):
    sim.request("open home")
    state = expect(sim, home_temperature="23.4°", home_humidity="46%", home_comfort="舒适", home_range="day",
                   home_history="chart", home_samples=144, home_scroll=0)
    assert state["home_temperature_range"].startswith("最低 ") and "最高" in state["home_temperature_range"]
    assert state["home_humidity_range"].endswith("%")
    shot(sim, "reading")
    assert idle_frames(sim) == 0, "the screen redraws while idle"


def test_charts(sim):
    sim.drag(200, 260, 200, 60)
    assert 185 <= sim.state()["home_scroll"] <= 200  # the drag less the touch slop
    shot(sim, "day_temperature")
    assert idle_frames(sim) == 0
    sim.swipe(200, 250, 200, 40)
    shot(sim, "day_humidity")
    sim.swipe(200, 80, 200, 280)
    sim.swipe(200, 80, 200, 280)
    expect(sim, home_scroll=0)

    day = sim.state()
    sim.settle(False)
    sim.touch("down", *WEEK)
    sim.touch("up", *WEEK)
    sim.advance(20)
    shot(sim, "range_moving")
    sim.settle(True)
    sim.advance(300)
    week = expect(sim, home_range="week", home_history="chart")
    # 168 hours less the 70 ten-minute slots (12 hours, one of them partly) without readings.
    assert 155 <= week["home_samples"] <= 157, week["home_samples"]
    assert week["home_temperature_range"] != day["home_temperature_range"]
    shot(sim, "week_reading")
    sim.drag(200, 260, 200, 60)
    shot(sim, "week_temperature")
    sim.swipe(200, 250, 200, 40)
    shot(sim, "week_humidity")
    sim.swipe(200, 80, 200, 280)
    sim.swipe(200, 80, 200, 280)
    sim.tap(*DAY)
    expect(sim, home_range="day", home_samples=144, home_temperature_range=day["home_temperature_range"])


def test_units(sim):
    celsius = sim.state()["home_temperature_range"]
    sim.request("set fahrenheit 1")
    sim.advance(100)
    state = expect(sim, home_temperature="74°", home_humidity="46%")
    assert state["home_temperature_range"] != celsius
    shot(sim, "fahrenheit")
    sim.drag(200, 260, 200, 60)
    shot(sim, "fahrenheit_day")
    sim.swipe(200, 80, 200, 280)
    room(sim, 39.2, 35)   # 102.6 °F: three digits take the smaller numerals
    expect(sim, home_temperature="103°", home_comfort="偏热", home_note="室温高于 81°")
    shot(sim, "fahrenheit_hot")
    sim.request("set fahrenheit 0")
    sim.advance(100)
    expect(sim, home_temperature="39.2°", home_note="室温高于 27°")


def test_comfort(sim):
    """The limits are 18 and 27 degrees, then 30 and 70 % humidity."""
    room(sim, 17.9, 50)
    expect(sim, home_temperature="17.9°", home_comfort="偏冷", home_note="室温低于 18°")
    shot(sim, "cold")
    room(sim, 18.0, 50)
    expect(sim, home_comfort="舒适")
    room(sim, 27.1, 50)
    expect(sim, home_comfort="偏热", home_note="室温高于 27°")
    room(sim, 22, 29)
    expect(sim, home_humidity="29%", home_comfort="干燥", home_note="湿度低于 30%")
    shot(sim, "dry")
    room(sim, 22, 71)
    expect(sim, home_comfort="潮湿", home_note="湿度高于 70%")
    shot(sim, "humid")
    room(sim, 9.5, 100)
    expect(sim, home_temperature="9.5°", home_humidity="100%")
    shot(sim, "cold_and_wet")
    sim.request("room off")
    sim.advance(SAMPLE_MS)
    expect(sim, home_temperature="--", home_humidity="--", home_comfort="", home_note="传感器没有读数")
    shot(sim, "no_sensor")
    room(sim, 23.4, 46)
    expect(sim, home_temperature="23.4°", home_comfort="舒适")


def test_english_and_dark(sim):
    sim.request("set language en")
    sim.advance(200)
    expect(sim, app="home", screen="Home", home_comfort="Comfortable",
           home_note="Good temperature and humidity")
    shot(sim, "en_reading")
    sim.drag(200, 260, 200, 60)
    shot(sim, "en_day_temperature")
    sim.swipe(200, 80, 200, 280)
    sim.tap(*WEEK)
    sim.swipe(200, 250, 200, 40)
    shot(sim, "en_week_humidity")
    sim.swipe(200, 80, 200, 280)
    sim.swipe(200, 80, 200, 280)
    room(sim, 22, 20)
    expect(sim, home_comfort="Dry", home_note="Humidity below 30%")
    shot(sim, "en_dry")
    room(sim, 23.4, 46)
    sim.request("set language zh")
    sim.advance(200)

    sim.request("set appearance 1")
    sim.advance(200)
    expect(sim, dark=True)
    shot(sim, "dark_reading")
    sim.drag(200, 260, 200, 60)
    shot(sim, "dark_day_temperature")
    sim.request("set appearance 0")
    sim.advance(200)

    # Away and back: the app is where it was left.
    scroll = sim.state()["home_scroll"]
    sim.request("home")
    expect(sim, scene="home")
    sim.request("open home")
    expect(sim, scene="app", app="home", home_scroll=scroll)


def main():
    shutil.rmtree(SHOTS, ignore_errors=True)
    test_first_hour()
    with Sim() as sim:
        live_a_week(sim)
        sim.request("set autolock 0")
        test_reading(sim)
        test_charts(sim)
        test_units(sim)
        test_comfort(sim)
        test_english_and_dark(sim)
    print("home: ok, shots in", SHOTS)


if __name__ == "__main__":
    main()
