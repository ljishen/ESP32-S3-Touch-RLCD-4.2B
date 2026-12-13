#!/usr/bin/env python3
"""Scenario test of installed apps (main/wasm) against the simulator.

    tools/env.sh python3 tests/ui/test_installed.py

Installs packages into the simulator's /data/apps (a --storage directory of its
own): the counter from sdk/examples, packages around two modules from
tests/fixtures/wasm (one loops forever, one pushes a screen on every tap), three
more copies of the counter (one with the id "clock", which has no dot as a
built-in app's; test.zz1, which fills Home; test.zz2, which has no place) and one
with a broken manifest. Rows are found with `row TITLE` and read back with
`rows`. Captures go to build/host/shots/installed/.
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
from devctl import CommandError  # noqa: E402

SHOTS = os.path.join(ROOT, "build", "host", "shots", "installed")
FIXTURES = os.path.join(ROOT, "tests", "fixtures", "wasm")
COUNTER = os.path.join(ROOT, "sdk", "examples", "counter")
COUNTER_ID = "example.counter"

# The first installed app takes the grid's fifth place: row 2, column 1.
COUNTER_ICON = (35 + 27, 34 + 84 + 27)
BACK_BUTTON = (24, 38)
SWITCH_X = 352


def shot(sim, name):
    return sim.shot(os.path.join(SHOTS, name + ".png"))


def expect(sim, **want):
    state = sim.state()
    for key, value in want.items():
        assert state[key] == value, f"{key}: expected {value!r}, got {state[key]!r}"
    return state


def row(sim, title):
    reply = sim.request("row " + title).split()
    return int(reply[2]), int(reply[3])


def tap_row(sim, title):
    sim.tap(*row(sim, title))
    sim.advance(400)


def rows(sim):
    listing = sim.request("rows").partition(" ")[2]
    return dict(item.split("=", 1) for item in listing.split("|")) if listing else {}


def install(storage):
    apps = os.path.join(storage, "data", "apps")
    shutil.copytree(COUNTER, os.path.join(apps, COUNTER_ID))
    for app_id, module, zh, en in [("test.spin", "loop", "空转", "Spin"), ("test.deep", "deep", "深处", "Deep")]:
        package = os.path.join(apps, app_id)
        os.makedirs(package)
        shutil.copy(os.path.join(FIXTURES, module + ".wasm"), os.path.join(package, "app.wasm"))
        shutil.copy(os.path.join(COUNTER, "icon.pbm"), package)
        with open(os.path.join(package, "manifest.json"), "w") as f:
            json.dump({"id": app_id, "version": "1.0.0", "api": 1, "name": {"zh": zh, "en": en}}, f,
                      ensure_ascii=False)
    # "clock" is a built-in app's id; without a dot the package is refused. Home has
    # four free places: the counter, test.deep, test.spin and test.zz1 take them, so
    # test.zz2 is left out.
    # test.zz2 names itself in English only: the capture 00_left_out_full shows that name in the Chinese banner.
    for app_id, name in [("clock", {"zh": "冒名", "en": "Impostor"}), ("test.zz1", {"zh": "一号", "en": "One"}),
                         ("test.zz2", {"en": "Two"})]:
        package = os.path.join(apps, app_id)
        shutil.copytree(COUNTER, package)
        with open(os.path.join(package, "manifest.json"), "w") as f:
            json.dump({"id": app_id, "version": "1.0.0", "api": 1, "name": name}, f, ensure_ascii=False)
    broken = os.path.join(apps, "broken")
    os.makedirs(broken)
    with open(os.path.join(broken, "manifest.json"), "w") as f:
        f.write("{not json")


def test_apps_left_out_are_named(sim):
    # One banner, posted when Home is first shown: test.zz2 has no place.
    sim.request("home")
    expect(sim, scene="home", overlay="banner")
    shot(sim, "00_left_out_full")
    sim.advance(4500)
    expect(sim, overlay="none")
    try:
        sim.request("open test.zz2")
    except CommandError:
        pass
    else:
        raise AssertionError("an app with no place on Home must not be installed")
    sim.request("open clock")
    expect(sim, app="clock", wasmError="")
    sim.request("home")
    sim.advance(600)


def test_home(sim):
    sim.request("home")
    expect(sim, scene="home")
    shot(sim, "01_home")
    sim.tap(*COUNTER_ICON)
    sim.advance(600)
    expect(sim, scene="app", app=COUNTER_ID, screen="计数器", depth=1, wasmError="")
    shot(sim, "02_counter")


def test_count(sim):
    assert rows(sim) == {"计数": "0", "加一": "", "清零": "", "加倍": "[off]", "详情": ""}, rows(sim)
    for _ in range(3):
        tap_row(sim, "加一")
    assert rows(sim)["计数"] == "3"
    _, y = row(sim, "加倍")
    sim.tap(SWITCH_X, y)
    sim.advance(300)
    assert rows(sim)["加倍"] == "[on]"
    tap_row(sim, "加一")
    assert rows(sim)["计数"] == "5"
    shot(sim, "03_counted")


def test_idle_draws_nothing(sim):
    sim.advance(300)
    sim.perf(reset=True)
    sim.advance(2000)
    assert sim.perf()["frames"] == 0, "an idle installed app must not draw"


def test_push_and_pop(sim):
    tap_row(sim, "详情")
    expect(sim, screen="详情", depth=2)
    assert rows(sim) == {"计数": "5", "返回": ""}, rows(sim)
    shot(sim, "04_details")
    tap_row(sim, "返回")
    expect(sim, screen="计数器", depth=1)
    # The system's Back works as well.
    tap_row(sim, "详情")
    sim.tap(*BACK_BUTTON)
    sim.advance(400)
    expect(sim, screen="计数器", depth=1)


def test_survives_leaving(sim):
    sim.request("home")
    expect(sim, scene="home", suspended=COUNTER_ID)
    sim.tap(*COUNTER_ICON)
    sim.advance(600)
    expect(sim, app=COUNTER_ID)
    assert rows(sim)["计数"] == "5"


def test_english_and_dark(sim):
    # A change of language keeps the app and its screens: each describes itself again.
    tap_row(sim, "详情")
    expect(sim, screen="详情", depth=2)
    sim.request("set language en")
    sim.advance(300)
    expect(sim, app=COUNTER_ID, screen="Details", depth=2)
    assert rows(sim) == {"Count": "5", "Back": ""}, rows(sim)
    tap_row(sim, "Back")
    expect(sim, screen="Counter", depth=1)
    assert rows(sim) == {"Count": "5", "Add": "", "Reset": "", "Double": "[on]", "Details": ""}, rows(sim)
    shot(sim, "05_english")
    # An app left at Home is kept as well, and speaks the new language when it is back.
    sim.request("home")
    sim.advance(600)
    sim.request("set language zh")
    sim.advance(300)
    expect(sim, scene="home", suspended=COUNTER_ID)
    sim.tap(*COUNTER_ICON)
    sim.advance(600)
    expect(sim, app=COUNTER_ID, screen="计数器", depth=1)
    assert rows(sim)["计数"] == "5"
    sim.request("set appearance 1")
    sim.advance(100)
    shot(sim, "06_dark")
    sim.request("set appearance 0")
    sim.advance(100)


def test_app_that_hangs_is_quit(sim):
    sim.request("open test.spin")
    sim.advance(600)
    expect(sim, scene="home", app="", suspended="", wasmError="instruction limit exceeded", overlay="banner")
    shot(sim, "07_quit_banner")
    sim.advance(5000)


def test_app_that_pushes_too_deep_is_quit(sim):
    sim.request("open test.deep")
    sim.advance(600)
    for depth in range(2, 9):
        tap_row(sim, "deeper")
        expect(sim, app="test.deep", depth=depth)
    tap_row(sim, "deeper")
    sim.advance(600)
    expect(sim, scene="home", app="", wasmError="more than 8 screens")
    sim.advance(5000)


def test_broken_package_is_left_out(sim):
    try:
        sim.request("open broken")
    except CommandError:
        return
    raise AssertionError("a package with a broken manifest must not be installed")


def main():
    for old in glob.glob(os.path.join(SHOTS, "*.png")):
        os.remove(old)
    os.makedirs(SHOTS, exist_ok=True)
    storage = tempfile.mkdtemp(prefix="installed-ui-")
    tests = [test_apps_left_out_are_named, test_home, test_count, test_idle_draws_nothing, test_push_and_pop, test_survives_leaving,
             test_english_and_dark, test_app_that_hangs_is_quit, test_app_that_pushes_too_deep_is_quit,
             test_broken_package_is_left_out]
    try:
        install(storage)
        with Sim(os.environ.get("SIM_BINARY"), args=["--storage", storage]) as sim:
            sim.request("set autolock 0")
            for test in tests:
                test(sim)
                print(f"ok   {test.__name__}")
    finally:
        shutil.rmtree(storage, ignore_errors=True)
    print(f"{len(tests)} scenarios passed; captures in {os.path.relpath(SHOTS, ROOT)}")


if __name__ == "__main__":
    main()
