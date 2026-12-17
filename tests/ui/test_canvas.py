#!/usr/bin/env python3
"""Scenario test of an app's canvas (API level 3, main/wasm/screen.cpp) against the simulator.

    tools/env.sh python3 tests/ui/test_canvas.py

Installs tests/fixtures/wasm/canvas.wasm as example.canvas into a --storage
directory of its own. Its screen 0 is a canvas: a square follows the last
touch, a touch up in the bottom-right corner pushes a list screen, whose row
"again" pushes the canvas over it. Captures go to build/host/shots/canvas/.
"""
import glob
import json
import os
import shutil
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, "tools"))
from simctl import Sim  # noqa: E402

SHOTS = os.path.join(ROOT, "build", "host", "shots", "canvas")
FIXTURES = os.path.join(ROOT, "tests", "fixtures", "wasm")
COUNTER = os.path.join(ROOT, "sdk", "examples", "counter")
APP_ID = "example.canvas"


def shot(sim, name):
    return sim.shot(os.path.join(SHOTS, name + ".png"))


def expect(sim, **want):
    state = sim.state()
    for key, value in want.items():
        assert state[key] == value, f"{key}: expected {value!r}, got {state[key]!r} in {state}"
    return state


def row(sim, title):
    reply = sim.request("row " + title).split()
    return int(reply[2]), int(reply[3])


def install(storage):
    package = os.path.join(storage, "data", "apps", APP_ID)
    os.makedirs(package)
    shutil.copy(os.path.join(FIXTURES, "canvas.wasm"), os.path.join(package, "app.wasm"))
    shutil.copy(os.path.join(COUNTER, "icon.pbm"), package)
    with open(os.path.join(package, "manifest.json"), "w") as f:
        json.dump({"id": APP_ID, "version": "1.0.0", "api": 3, "name": {"en": "Canvas", "zh": "画布"}}, f)


def test_canvas(sim):
    sim.request("open " + APP_ID)
    sim.advance(600)
    # The whole screen is the game's: no status bar, the home indicator over it.
    expect(sim, scene="app", app=APP_ID, statusBar=False, homeIndicator=True, wasmError="")
    sim.touch("down", 300, 150)
    sim.advance(100)
    shot(sim, "canvas")
    sim.touch("up", 300, 150)
    # The app draws each beat, the same as the last once the finger is up: the
    # system presents none of those (the unit tests count the app's frames).
    sim.advance(100)
    sim.request("perf reset")
    sim.advance(1000)
    frames = json.loads(sim.request("perf").split(" ", 1)[1])["frames"]
    assert frames == 0, f"frames presented in 1 s of a canvas that does not change: {frames}"
    # It guards its exit: the first pull up only shows the hint, which goes
    # after a while; a second pull while it shows goes home.
    sim.swipe(200, 297, 200, 140, 200)
    sim.advance(300)
    expect(sim, scene="app", app=APP_ID, exitHint=True)
    shot(sim, "exit-hint")
    sim.advance(2500)
    expect(sim, scene="app", exitHint=False)
    sim.swipe(200, 297, 200, 140, 200)
    sim.advance(300)
    sim.swipe(200, 297, 200, 140, 200)
    sim.advance(800)
    expect(sim, scene="home", exitHint=False)
    sim.request("open " + APP_ID)
    sim.advance(600)
    # A screen it pushes is a list again, under the status bar.
    sim.tap(380, 280)
    sim.advance(600)
    expect(sim, screen="seen", statusBar=True)
    shot(sim, "pushed")
    # A canvas over the list guards going back as well. A stray pull back,
    # then a stray pull up, each only shows a hint: the game stays.
    sim.tap(*row(sim, "again"))
    sim.advance(600)
    expect(sim, statusBar=False, exitHint=False)
    sim.swipe(2, 150, 300, 150, 200)
    sim.advance(300)
    expect(sim, scene="app", statusBar=False, exitHint=True)
    shot(sim, "back-hint")
    sim.swipe(200, 297, 200, 140, 200)
    sim.advance(300)
    expect(sim, scene="app", statusBar=False, exitHint=True)
    sim.advance(2500)
    # Two pulls back go back to the list, which does not guard: one pull goes
    # back to the canvas under it.
    sim.swipe(2, 150, 300, 150, 200)
    sim.advance(300)
    sim.swipe(2, 150, 300, 150, 200)
    sim.advance(600)
    expect(sim, screen="seen", statusBar=True)
    sim.swipe(2, 150, 300, 150, 200)
    sim.advance(600)
    expect(sim, statusBar=False, exitHint=False)
    sim.key("home")
    sim.advance(600)
    expect(sim, scene="home", statusBar=True)


def main():
    for old in glob.glob(os.path.join(SHOTS, "*.png")):
        os.remove(old)
    os.makedirs(SHOTS, exist_ok=True)
    storage = tempfile.mkdtemp(prefix="canvas-ui-")
    try:
        install(storage)
        with Sim(os.environ.get("SIM_BINARY"), args=["--storage", storage]) as sim:
            sim.request("set autolock 0")
            test_canvas(sim)
            print("ok  test_canvas")
    finally:
        shutil.rmtree(storage, ignore_errors=True)
    print(f"1 tests passed; captures in {os.path.relpath(SHOTS, ROOT)}")


if __name__ == "__main__":
    main()
