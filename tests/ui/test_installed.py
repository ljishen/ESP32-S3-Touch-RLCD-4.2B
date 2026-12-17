#!/usr/bin/env python3
"""Scenario test of installed apps (main/wasm) against the simulator.

    tools/env.sh python3 tests/ui/test_installed.py

Installs packages into the simulator's /data/apps (a --storage directory of its
own): the counter from sdk/examples, packages around two modules from
tests/fixtures/wasm (one loops forever, one pushes a screen on every tap), two
more copies of the counter (one with the id "clock", which has no dot as a
built-in app's, and test.zz2, which opens Home's second page) and one with a
broken manifest. test_rescan adds and removes packages
while the simulator runs and has it read them again, one of them updated while it
runs; test_replaced_package_is_freed updates the open counter and checks its old
package goes once it closes. Rows are found with `row TITLE` and read
back with `rows`. The last scenario starts the simulator again on a layout that
moves test.zz2, left in home.json.new as an interrupted save leaves it. Captures go to build/host/shots/installed/.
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

# The first installed app takes the grid's sixth place: row 2, column 2.
COUNTER_ICON = (35 + 92 + 27, 34 + 84 + 27)
FIRST_ICON = (35 + 27, 34 + 27)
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
    # "clock" is a built-in app's id; without a dot the package is refused. Home's
    # first page has three free places after the built-in apps: the counter,
    # test.deep and test.spin take them, so test.zz2 goes to a second page.
    for app_id, name in [("clock", {"zh": "冒名", "en": "Impostor"}), ("test.zz2", {"en": "Two"})]:
        package = os.path.join(apps, app_id)
        shutil.copytree(COUNTER, package)
        with open(os.path.join(package, "manifest.json"), "w") as f:
            json.dump({"id": app_id, "version": "1.0.0", "api": 1, "name": name}, f, ensure_ascii=False)
    broken = os.path.join(apps, "broken")
    os.makedirs(broken)
    with open(os.path.join(broken, "manifest.json"), "w") as f:
        f.write("{not json")


def home_json(storage):
    with open(os.path.join(storage, "data", "home.json")) as f:
        return json.load(f)


def test_second_page(sim, storage):
    # No banner: an app past the first page's places gets a page of its own.
    sim.request("home")
    sim.advance(600)
    expect(sim, scene="home", overlay="none", homePage=0, homePages=2)
    layout = home_json(storage)
    assert layout["version"] == 1 and layout["pages"][1] == ["test.zz2"], layout
    assert COUNTER_ID in layout["pages"][0] and "clock" not in layout["pages"][0], layout
    sim.swipe(320, 120, 80, 120, 200)
    sim.advance(600)
    expect(sim, homePage=1)
    shot(sim, "00_second_page")
    sim.tap(*FIRST_ICON)
    sim.advance(600)
    expect(sim, scene="app", app="test.zz2", wasmError="")
    # Back at Home, the page it was opened from still shows.
    sim.request("home")
    sim.advance(600)
    expect(sim, scene="home", homePage=1)
    sim.swipe(80, 120, 320, 120, 200)
    sim.advance(600)
    expect(sim, homePage=0)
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


def test_all_apps(sim):
    # Installed apps are in All Apps too, by name: 计数器 (ji shu qi) comes first,
    # before 计算器 (ji suan qi). All Apps is the page after the two grid pages.
    sim.request("home")
    sim.advance(600)
    for _ in range(2):
        sim.swipe(320, 120, 80, 120, 200)
        sim.advance(600)
    expect(sim, homeAllApps=True, homePage=2)
    shot(sim, "03_all_apps")
    sim.tap(200, 20 + 40 + 8 + 28)
    sim.advance(600)
    expect(sim, scene="app", app=COUNTER_ID)
    # The scenarios after this one tap the first page's icons.
    sim.request("home")
    sim.advance(600)
    for _ in range(2):
        sim.swipe(80, 120, 320, 120, 200)
        sim.advance(600)
    expect(sim, homePage=0)
    sim.tap(*COUNTER_ICON)
    sim.advance(600)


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


def add_copy(storage, app_id, name):
    package = os.path.join(storage, "data", "apps", app_id)
    shutil.copytree(COUNTER, package)
    with open(os.path.join(package, "manifest.json"), "w") as f:
        json.dump({"id": app_id, "version": "1.0.0", "api": 1, "name": name}, f, ensure_ascii=False)


def opens(sim, app_id):
    try:
        sim.request("open " + app_id)
    except CommandError:
        return False
    return True


def test_rescan(sim, storage):
    # Installed while the counter is open: it keeps running and its new page-mate shows.
    sim.request("open " + COUNTER_ID)
    sim.advance(600)
    count = rows(sim)["计数"]
    add_copy(storage, "test.zz3", {"zh": "三号", "en": "Three"})
    sim.request("rescan")
    expect(sim, scene="app", app=COUNTER_ID, homePages=2, appsScanning=False, appsScanError="")
    tap_row(sim, "加一")
    assert rows(sim)["计数"] == str(int(count) + 1), rows(sim)
    assert home_json(storage)["pages"][1] == ["test.zz2", "test.zz3"], home_json(storage)
    # Removed while suspended: it is quit, and its place closes up.
    sim.request("open test.zz2")
    sim.advance(600)
    sim.request("home")
    sim.advance(600)
    expect(sim, suspended="test.zz2")
    shutil.rmtree(os.path.join(storage, "data", "apps", "test.zz2"))
    sim.request("rescan")
    expect(sim, scene="home", suspended="")
    assert home_json(storage)["pages"][1] == ["test.zz3"], home_json(storage)
    assert not opens(sim, "test.zz2"), "a removed app must not open"
    # Removed while open: back to Home, and the emptied page goes.
    sim.request("open test.zz3")
    sim.advance(600)
    shutil.rmtree(os.path.join(storage, "data", "apps", "test.zz3"))
    sim.request("rescan")
    sim.advance(600)
    expect(sim, scene="home", app="", suspended="", homePages=1)
    # test.zz2 back: on a second page again, after the others.
    add_copy(storage, "test.zz2", {"en": "Two"})
    sim.request("rescan")
    expect(sim, homePages=2)
    assert home_json(storage)["pages"][1] == ["test.zz2"], home_json(storage)
    # The page showing goes: Home shows the last grid page left, not All Apps after it.
    sim.swipe(320, 120, 80, 120, 200)
    sim.advance(600)
    expect(sim, homePage=1, homeAllApps=False)
    shutil.rmtree(os.path.join(storage, "data", "apps", "test.zz2"))
    sim.request("rescan")
    sim.advance(600)
    expect(sim, homePages=1, homePage=0, homeAllApps=False)
    add_copy(storage, "test.zz2", {"en": "Two"})
    sim.request("rescan")
    expect(sim, homePages=2)
    assert opens(sim, "test.zz2")
    sim.advance(600)
    # Updated while open to another module: it goes on running the old version,
    # the packages that did not change are reused, and the next launch runs the new one.
    assert "计数" in rows(sim), rows(sim)
    made = sim.state()["appsPackagesMade"]
    package = os.path.join(storage, "data", "apps", "test.zz2")
    shutil.copy(os.path.join(FIXTURES, "deep.wasm"), os.path.join(package, "app.wasm"))
    with open(os.path.join(package, "manifest.json"), "w") as f:
        json.dump({"id": "test.zz2", "version": "1.0.1", "api": 1, "name": {"en": "Two"}}, f)
    sim.request("rescan")
    expect(sim, app="test.zz2", appsPackagesMade=made + 1)
    count = int(rows(sim)["计数"])
    tap_row(sim, "加一")
    assert rows(sim)["计数"] == str(count + 1), rows(sim)
    sim.request("open " + COUNTER_ID)
    sim.advance(600)
    sim.request("open test.zz2")
    sim.advance(600)
    expect(sim, app="test.zz2")
    assert "deeper" in rows(sim), rows(sim)
    sim.request("home")
    sim.advance(600)


def test_replaced_package_is_freed(sim, storage):
    # Updated while open: the table and the running app hold one package each
    # until the app closes; then only the new one is left.
    held = sim.state()["appsPackages"]
    sim.request("open " + COUNTER_ID)
    sim.advance(600)
    manifest = os.path.join(storage, "data", "apps", COUNTER_ID, "manifest.json")
    with open(manifest) as f:
        updated = json.load(f)
    updated["version"] = "1.0.1"
    with open(manifest, "w") as f:
        json.dump(updated, f, ensure_ascii=False)
    count = int(rows(sim)["计数"])
    sim.request("rescan")
    expect(sim, app=COUNTER_ID, appsPackages=held + 1)
    tap_row(sim, "加一")  # still running, on the package it was opened from
    assert rows(sim)["计数"] == str(count + 1), rows(sim)
    sim.request("open test.zz2")
    sim.advance(600)
    expect(sim, app="test.zz2", appsPackages=held)
    sim.request("home")
    sim.advance(600)


def test_layout_is_kept(storage):
    # Moved to the front of the first page, test.zz2 is found there on the next start.
    # The layout is left as a save leaves it when power is lost between removing
    # home.json and renaming the new one; it needs no change, so nothing saves it again.
    layout = home_json(storage)
    first = ["test.zz2"] + layout["pages"][0]
    moved = [first[:8], [first[8]]]
    os.remove(os.path.join(storage, "data", "home.json"))
    with open(os.path.join(storage, "data", "home.json.new"), "w") as f:
        json.dump({"version": 1, "pages": moved}, f)
    with Sim(os.environ.get("SIM_BINARY"), args=["--storage", storage]) as sim:
        sim.request("set autolock 0")
        sim.request("home")
        sim.advance(600)
        expect(sim, homePage=0, homePages=2)
        sim.tap(*FIRST_ICON)
        sim.advance(600)
        expect(sim, scene="app", app="test.zz2")
    assert home_json(storage)["pages"] == moved, home_json(storage)
    assert not os.path.exists(os.path.join(storage, "data", "home.json.new"))


def main():
    for old in glob.glob(os.path.join(SHOTS, "*.png")):
        os.remove(old)
    os.makedirs(SHOTS, exist_ok=True)
    storage = tempfile.mkdtemp(prefix="installed-ui-")
    tests = [test_second_page, test_home, test_all_apps, test_count, test_idle_draws_nothing, test_push_and_pop, test_survives_leaving,
             test_english_and_dark, test_app_that_hangs_is_quit, test_app_that_pushes_too_deep_is_quit,
             test_broken_package_is_left_out, test_rescan, test_replaced_package_is_freed]
    try:
        install(storage)
        with Sim(os.environ.get("SIM_BINARY"), args=["--storage", storage]) as sim:
            sim.request("set autolock 0")
            for test in tests:
                if test in (test_second_page, test_rescan, test_replaced_package_is_freed):
                    test(sim, storage)
                else:
                    test(sim)
                print(f"ok   {test.__name__}")
        test_layout_is_kept(storage)
        print("ok   test_layout_is_kept")
    finally:
        shutil.rmtree(storage, ignore_errors=True)
    print(f"{len(tests) + 1} scenarios passed; captures in {os.path.relpath(SHOTS, ROOT)}")


if __name__ == "__main__":
    main()
