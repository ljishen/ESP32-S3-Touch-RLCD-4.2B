#!/usr/bin/env python3
"""Scenario test of the example game sdk/examples/dodge (API level 3) against the simulator.

    tools/env.sh python3 tests/ui/test_dodge.py

Installs the example as built by tools/build_wasm.sh into a --storage directory
of its own, plays until a block hits the ship with a score, and checks that the
best score is saved; after a restart the app opens again with it (the capture
best.png shows it). Captures go to build/host/shots/dodge/.
"""
import glob
import json
import os
import shutil
import struct
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, "tools"))
from simctl import Sim  # noqa: E402

SHOTS = os.path.join(ROOT, "build", "host", "shots", "dodge")
EXAMPLE = os.path.join(ROOT, "sdk", "examples", "dodge")
APP_ID = "example.dodge"


def shot(sim, name):
    return sim.shot(os.path.join(SHOTS, name + ".png"))


def expect(sim, **want):
    state = sim.state()
    for key, value in want.items():
        assert state[key] == value, f"{key}: expected {value!r}, got {state[key]!r} in {state}"
    return state


def install(storage):
    package = os.path.join(storage, "data", "apps", APP_ID)
    os.makedirs(package)
    for name in ("app.wasm", "icon.pbm", "manifest.json"):
        shutil.copy(os.path.join(EXAMPLE, name), package)


def saves(storage):
    return glob.glob(os.path.join(storage, "data", "appdata", APP_ID, "save-*"))


def presented(sim, ms):
    sim.request("perf reset")
    sim.advance(ms)
    return json.loads(sim.request("perf").split(" ", 1)[1])["frames"]


def test_play(sim, storage):
    sim.request("open " + APP_ID)
    sim.advance(600)
    expect(sim, scene="app", app=APP_ID, statusBar=False, wasmError="")
    shot(sim, "ready")
    # The ready panel is still: nothing is presented until a touch starts it.
    frames = presented(sim, 1000)
    assert frames == 0, f"frames presented in 1 s of the ready panel: {frames}"
    sim.touch("down", 200, 200)
    sim.touch("up", 200, 200)
    frames = presented(sim, 1000)
    assert frames > 10, f"frames presented in the first second of a game: {frames}"
    shot(sim, "playing")
    # The ship stays put, so a block hits it before long. A game over with
    # no score saves nothing: a touch every 2 s starts the next.
    for _ in range(150):
        if saves(storage):
            break
        sim.advance(2000)
        sim.touch("down", 200, 200)
        sim.touch("up", 200, 200)
        expect(sim, scene="app", wasmError="")
    assert saves(storage), f"no best score saved under {storage}/data/appdata after 300 s of play"
    # A save file is a 16-byte header (svc/appdata.cpp), then the app's bytes: here its int.
    with open(saves(storage)[0], "rb") as f:
        data = f.read()
    best = struct.unpack("<i", data[16:])[0] if len(data) == 20 else None
    assert best and best > 0, f"saved best score: expected an int above 0 after the header, got {data[16:]!r}"
    shot(sim, "over")
    sim.key("home")
    sim.advance(600)
    expect(sim, scene="home")


def main():
    for old in glob.glob(os.path.join(SHOTS, "*.png")):
        os.remove(old)
    os.makedirs(SHOTS, exist_ok=True)
    storage = tempfile.mkdtemp(prefix="dodge-ui-")
    try:
        install(storage)
        with Sim(os.environ.get("SIM_BINARY"), args=["--storage", storage]) as sim:
            sim.request("set autolock 0")
            test_play(sim, storage)
            print("ok  test_play")
        # A new run loads the best score in its first build: shown in the ready panel.
        with Sim(os.environ.get("SIM_BINARY"), args=["--storage", storage]) as sim:
            sim.request("open " + APP_ID)
            sim.advance(600)
            expect(sim, scene="app", app=APP_ID, wasmError="")
            shot(sim, "best")
            print("ok  test_best_loaded")
    finally:
        shutil.rmtree(storage, ignore_errors=True)
    print(f"2 tests passed; captures in {os.path.relpath(SHOTS, ROOT)}")


if __name__ == "__main__":
    main()
