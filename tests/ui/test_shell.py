#!/usr/bin/env python3
"""Scenario test of the system shell against the simulator.

    tools/env.sh python3 tests/ui/test_shell.py [test-name ...]

Runs on the real apps. Settings stands for an app with a second level: its root
and its General page, found with the console's `row TITLE`. Each test starts its own simulator, drives
the shell with touches, buttons and the console's test hooks, asserts on the
shell's fields in `state`, and writes captures to build/host/shots/shell/.

The simulator boots at 21:41:00 local time and has run 3 s when a test starts.
"""
import json
import os
import shutil
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, "tools"))
from simctl import Sim  # noqa: E402

SHOTS = os.path.join(ROOT, "build", "host", "shots", "shell")

# Home: icon centres (DESIGN.md: first icon at (35, 34), pitch 92 x 84; dock at y = 214).
GRID = {"calendar": (62, 61), "photos": (154, 61), "home": (246, 61), "calculator": (338, 61)}
DOCK = {"clock": (62, 248), "weather": (154, 248), "music": (246, 248), "settings": (338, 248)}
ICONS = {**GRID, **DOCK}
# The grid's first place.
SLOT0 = GRID["calendar"]
# Editing Home: Done, in the status bar's place at the top right.
DONE = (356, 18)
REMOVE_STORAGE = tempfile.mkdtemp(prefix="shell-remove-")
# The editing test keeps /data here, to read home.json.
EDIT_STORAGE = tempfile.mkdtemp(prefix="shell-edit-")
# All Apps: the centre of its list's row `i` (56 px rows under a 40 px title, from y = 20).
def all_apps_row(i):
    return (200, 20 + 40 + 8 + 28 + 56 * i)
# StandBy, widgets page.
WEATHER_WIDGET = (344, 94)
INDOOR_WIDGET = (344, 222)
TIME_BLOCK = (140, 150)
# Control Center, at rest: a 236 px panel 8 px from the top right.
CC_WIFI, CC_DND, CC_DARK, CC_LOW_POWER = (190, 42), (246, 42), (190, 98), (246, 98)
CC_TIMER, CC_ALARM = (358, 42), (358, 98)
CC_VOLUME_X, CC_VOLUME_TOP, CC_VOLUME_BOTTOM = 302, 24, 116
CC_PREVIOUS, CC_PLAY, CC_NEXT = (284, 158), (320, 158), (356, 158)
BANNER = (200, 28)
PILL = (200, 10)
HOME_INDICATOR = (200, 293)
# Ringing overlay.
RING_STOP_ONLY, RING_SNOOZE, RING_STOP = (200, 236), (116, 236), (284, 236)
# Setup.
SETUP_ACTION = (200, 254)
SETUP_CHINESE, SETUP_ENGLISH = (200, 131), (200, 205)
SETUP_BAR_RIGHT = (372, 18)
SETUP_NETWORKS = {"Home": (150, 135), "Cafe Guest": (150, 175), "Office-5G": (150, 215)}


def shot(sim, name):
    return sim.shot(os.path.join(SHOTS, name + ".png"))


def record(sim, name, ms):
    """One capture per frame for the next `ms`, in a directory of its own."""
    directory = os.path.join(SHOTS, name)
    shutil.rmtree(directory, ignore_errors=True)
    sim.record(directory, ms)


def expect(sim, **want):
    state = sim.state()
    for key, value in want.items():
        assert state[key] == value, f"{key}: expected {value!r}, got {state[key]!r} in {state}"
    return state


def setting(sim, key):
    return sim.request(f"get {key}").split(" ", 1)[1]


def frames(sim):
    return sim.perf()["frames"]


def open_general(sim, title="通用"):
    """With Settings on screen at its root: taps through to General, a second level."""
    reply = sim.request("row " + title).split()
    sim.tap(int(reply[2]), int(reply[3]))
    sim.advance(400)


def swipe_home(sim):
    sim.swipe(200, 297, 200, 140, 200)


def pull_control_center(sim):
    sim.swipe(340, 4, 340, 170, 250)


def to_minute_start(sim):
    """Runs just past the next minute boundary, so a following wait of under 58 s
    crosses none. Returns nothing; the minute's own redraw has been presented."""
    into = sim.state()["uptime_ms"] % 60000
    sim.advance(60000 - into + 1000)


def assert_idle(sim, what):
    """An idle scene presents nothing within a minute, and one frame when the
    minute changes (the time it shows)."""
    to_minute_start(sim)
    sim.perf(reset=True)
    sim.advance(50000)
    assert frames(sim) == 0, f"{what}: {frames(sim)} frames while idle"
    sim.advance(20000)
    assert frames(sim) == 1, f"{what}: {frames(sim)} frames across a minute"


# --- StandBy ------------------------------------------------------------------------


def test_standby_pages(sim):
    expect(sim, scene="standby", standbyPage=0, standbyFace=0, statusBar=False, homeIndicator=False, overlay="none")
    sim.request("standby 0")  # as coming back to StandBy does: the dots show
    expect(sim, standbyDots=True)
    shot(sim, "standby_widgets")
    sim.advance(2100)
    expect(sim, standbyDots=False)
    shot(sim, "standby_widgets_rest")

    sim.swipe(300, 150, 80, 150)
    expect(sim, standbyPage=1, standbyFace=0, standbyDots=True)
    assert setting(sim, "sb_page") == "1"
    shot(sim, "standby_digital")
    sim.swipe(200, 220, 200, 60)
    expect(sim, standbyPage=1, standbyFace=1)
    assert setting(sim, "sb_face") == "1"
    shot(sim, "standby_analog")
    sim.swipe(200, 220, 200, 60)
    expect(sim, standbyFace=2)
    shot(sim, "standby_world")
    sim.swipe(200, 220, 200, 60)  # the last face: it springs back
    expect(sim, standbyFace=2)
    sim.swipe(200, 60, 200, 220)
    expect(sim, standbyFace=1)

    sim.swipe(300, 150, 80, 150)
    expect(sim, standbyPage=2, standbyDots=True)
    shot(sim, "standby_photo")
    sim.advance(2100)
    expect(sim, standbyDots=False)
    shot(sim, "standby_photo_rest")
    sim.swipe(300, 150, 80, 150)  # the last page
    expect(sim, standbyPage=2)
    # A drag that does not go far enough returns to the page; the dots show meanwhile.
    sim.drag(100, 150, 160, 150)
    expect(sim, standbyPage=2, standbyDots=True)
    sim.swipe(80, 150, 300, 150)
    sim.swipe(80, 150, 300, 150)
    expect(sim, standbyPage=0, scene="standby")


def test_standby_widgets(sim):
    for point, app in ((WEATHER_WIDGET, "weather"), (INDOOR_WIDGET, "home"), (TIME_BLOCK, "clock")):
        sim.request("standby 0")
        expect(sim, scene="standby")
        if app == "weather":
            sim.touch("down", *point)
            shot(sim, "standby_widget_pressed")
            sim.touch("up", *point)
            sim.advance(400)
        else:
            sim.tap(*point)
        expect(sim, scene="app", app=app, statusBar=True)
    # A tap between the widgets and outside the time opens nothing.
    sim.request("standby 0")
    sim.tap(150, 280)
    expect(sim, scene="standby")


def test_standby_status_line(sim):
    expect(sim, standbyStatus="")
    sim.request("inject alarm 30")
    expect(sim, standbyStatus="alarm")
    shot(sim, "standby_next_alarm")
    sim.request("inject radio")
    sim.advance(1500)
    expect(sim, standbyStatus="music_note")
    shot(sim, "standby_now_playing")
    sim.request("inject timer 300")
    expect(sim, standbyStatus="timer")
    shot(sim, "standby_timer")
    # The countdown is live: one frame a second, no more.
    sim.perf(reset=True)
    sim.advance(5000)
    assert 4 <= frames(sim) <= 6, frames(sim)


def test_standby_low_battery(sim):
    sim.request("battery 3300")
    sim.advance(60000)
    shot(sim, "standby_low_battery")
    sim.request("standby 2")
    shot(sim, "standby_photo_low_battery")


# --- Home, apps -----------------------------------------------------------------------


def test_home_and_apps(sim):
    swipe_home(sim)  # StandBy lifts away
    expect(sim, scene="home", app="", statusBar=True, homeIndicator=True)
    shot(sim, "home")

    # Touching an icon dims it; sliding off lets go without launching.
    sim.touch("down", *GRID["photos"])
    shot(sim, "home_pressed")
    sim.touch("move", 154, 140)
    sim.touch("up", 154, 140)
    sim.advance(300)
    expect(sim, scene="home")
    sim.tap(200, 150)  # between the icons
    expect(sim, scene="home")

    # Launch: the app grows from its icon (one capture per frame in open/).
    record(sim, "open", 400)
    sim.settle(False)
    sim.tap(*DOCK["settings"])
    expect(sim, scene="app", transitioning=True, statusBar=False)
    sim.settle(True)
    sim.advance(400)
    expect(sim, scene="app", app="settings", screen="设置", depth=1, transitioning=False, suspended="", statusBar=True)
    shot(sim, "app")

    open_general(sim)
    expect(sim, depth=2, screen="通用")
    shot(sim, "app_detail")

    # Home: the app shrinks back into its icon (close/), and stays suspended.
    record(sim, "close", 500)
    sim.settle(False)
    swipe_home(sim)
    expect(sim, scene="home", transitioning=True)
    sim.settle(True)
    sim.advance(400)
    expect(sim, scene="home", app="", suspended="settings", transitioning=False)

    # Reopening resumes where it was.
    sim.tap(*DOCK["settings"])
    expect(sim, scene="app", app="settings", depth=2)
    # Back by the left edge.
    sim.swipe(3, 150, 220, 150, 250)
    expect(sim, depth=1, screen="设置")
    sim.swipe(3, 150, 220, 150, 250)  # nothing to go back to
    expect(sim, scene="app", depth=1)

    # Another app replaces the suspended one.
    open_general(sim)
    sim.key("home")
    expect(sim, scene="home", suspended="settings")
    sim.tap(*GRID["calendar"])
    expect(sim, scene="app", app="calendar", depth=1)
    sim.key("home")
    expect(sim, suspended="calendar")
    sim.tap(*DOCK["settings"])
    expect(sim, app="settings", depth=1)  # launched cold

    for name, point in ICONS.items():
        sim.key("home")
        sim.tap(*point)
        expect(sim, scene="app", app=name)


def test_home_all_apps(sim):
    sim.request("set autolock 0")
    sim.request("home")
    sim.advance(600)
    expect(sim, homePages=1, homePage=0, homeAllApps=False)
    # The page after the last grid page; the dock and the dots slide away with it.
    sim.swipe(320, 120, 80, 120, 200)
    sim.advance(600)
    expect(sim, homePage=1, homeAllApps=True)
    shot(sim, "all_apps")
    # By pinyin: 计算器 (ji suan), 家居 (jia ju), 日历 (ri li), 商店 ...; the dock's apps too.
    sim.tap(*all_apps_row(2))
    sim.advance(600)
    expect(sim, scene="app", app="calendar")
    sim.key("home")
    sim.advance(600)
    expect(sim, scene="home", homeAllApps=True)
    # Where Settings sits in the dock, All Apps has a row of its list: 商店.
    sim.tap(*DOCK["settings"])
    sim.advance(600)
    expect(sim, scene="app", app="store")
    sim.key("home")
    sim.advance(600)
    # A dock app opened from All Apps zooms from the middle, not from the dock gone below.
    sim.drag(200, 250, 200, 194)  # one row up: 设置, below 商店, comes into view
    sim.advance(600)
    record(sim, "all_apps_open_dock_app", 300)
    sim.tap(*all_apps_row(3))
    sim.advance(600)
    expect(sim, scene="app", app="settings")
    sim.key("home")
    sim.advance(600)
    # The list comes back where it was left, from an app and from the grid:
    # row 3 is still 设置, not 商店 as at the top.
    sim.tap(*all_apps_row(3))
    sim.advance(600)
    expect(sim, scene="app", app="settings")
    sim.key("home")
    sim.advance(600)
    sim.swipe(80, 120, 320, 120, 200)
    sim.advance(600)
    expect(sim, homePage=0, homeAllApps=False)
    sim.swipe(320, 120, 80, 120, 200)
    sim.advance(600)
    sim.tap(*all_apps_row(3))
    sim.advance(600)
    expect(sim, scene="app", app="settings")
    sim.key("home")
    sim.advance(600)
    sim.swipe(200, 250, 200, 60, 120)  # to the end of the list
    sim.advance(1500)
    shot(sim, "all_apps_end")
    assert_idle(sim, "All Apps")
    # Back on the grid, the dock is back.
    sim.swipe(80, 120, 320, 120, 200)
    sim.advance(600)
    expect(sim, homePage=0, homeAllApps=False)
    sim.tap(*DOCK["settings"])
    expect(sim, scene="app", app="settings")
    # In English the list is by the English names: Calculator, Calendar, Clock, Home ...
    sim.request("set language en")
    sim.key("home")
    sim.advance(600)
    sim.swipe(320, 120, 80, 120, 200)
    sim.advance(600)
    sim.swipe(200, 60, 200, 250, 120)  # still at the end, as left: back to the top
    sim.advance(1500)
    shot(sim, "all_apps_en")
    sim.tap(*all_apps_row(2))
    sim.advance(600)
    expect(sim, scene="app", app="clock")


def home_json(storage=EDIT_STORAGE):
    with open(os.path.join(storage, "data", "home.json")) as f:
        return json.load(f)["pages"]


def drag_icon(sim, start, points):
    """Picks up the icon at `start` (Home editing) and drags it through `points`,
    each a point and how long the finger rests there."""
    sim.touch("down", *start)
    sim.advance(60)
    x, y = start
    for (tx, ty), rest in points:
        for i in range(1, 11):
            sim.touch("move", x + (tx - x) * i // 10, y + (ty - y) * i // 10)
            sim.advance(20)
        x, y = tx, ty
        sim.advance(rest)
    sim.touch("up", x, y)
    sim.advance(500)


def test_home_edit(sim):
    sim.request("set autolock 0")
    sim.request("home")
    sim.advance(600)
    # A long press edits: the icons wobble, Done takes the status bar's place.
    sim.hold(*GRID["calendar"], 700)
    expect(sim, scene="home", homeEditing=True, statusBar=False)
    shot(sim, "edit")
    sim.perf(reset=True)
    sim.advance(1000)
    assert 6 <= frames(sim) <= 10, f"{frames(sim)} frames a second of wobble"
    # A tap on an icon opens nothing while editing.
    sim.tap(*GRID["home"])
    expect(sim, scene="home", homeEditing=True)

    # Dragged within the page, the others make room.
    drag_icon(sim, GRID["calendar"], [(GRID["home"], 100)])
    assert home_json() == [["photos", "home", "calendar", "calculator", "store"]], home_json()
    # Held at the right side, the pages turn to the empty one editing adds:
    # Photos, first now, goes there.
    sim.touch("down", *SLOT0)
    sim.advance(60)
    for x in range(62, 396, 16):
        sim.touch("move", x, 80)
        sim.advance(20)
    sim.advance(800)
    expect(sim, homePage=1, homePages=1)
    sim.touch("move", 200, 80)
    sim.advance(100)
    shot(sim, "edit_dragging")
    sim.touch("up", 200, 80)
    sim.advance(600)
    expect(sim, homePage=1, homePages=2, homeEditing=True)
    assert home_json() == [["home", "calendar", "calculator", "store"], ["photos"]], home_json()

    # Alone on its page, dragged to the next (empty) one: its old page goes, and
    # Home shows the page it is on, which the next drag aims at.
    sim.touch("down", *SLOT0)
    sim.advance(60)
    for x in range(62, 396, 16):
        sim.touch("move", x, 80)
        sim.advance(20)
    sim.advance(800)
    expect(sim, homePage=2)
    sim.touch("up", 395, 80)
    sim.advance(600)
    expect(sim, homePage=1, homePages=2)
    # Held at the left side for one turn, it reaches the first page and goes in
    # first there; then back, alone on the next page.
    drag_icon(sim, SLOT0, [((10, 80), 800)])
    assert home_json() == [["photos", "home", "calendar", "calculator", "store"]], home_json()
    expect(sim, homePage=0, homePages=1)
    drag_icon(sim, SLOT0, [((392, 80), 800)])
    assert home_json() == [["home", "calendar", "calculator", "store"], ["photos"]], home_json()
    expect(sim, homePage=1)
    # The last icon of a page dragged to the front.
    sim.swipe(80, 160, 320, 160, 200)
    sim.advance(600)
    expect(sim, homePage=0)
    drag_icon(sim, (338, 61), [(SLOT0, 100)])
    assert home_json() == [["store", "home", "calendar", "calculator"], ["photos"]], home_json()
    drag_icon(sim, SLOT0, [((338, 61), 100)])
    assert home_json() == [["home", "calendar", "calculator", "store"], ["photos"]], home_json()
    # home.json is on flash. Each save replaces the file (a new inode); the
    # mtime alone may not move within a few milliseconds.
    saved = os.path.join(EDIT_STORAGE, "data", "home.json")
    written = (os.stat(saved).st_ino, os.stat(saved).st_mtime_ns)
    drag_icon(sim, SLOT0, [((200, 120), 100), (SLOT0, 100)])
    # Alone on its page, taken to the empty page editing adds.
    sim.swipe(320, 160, 80, 160, 200)
    sim.advance(600)
    drag_icon(sim, SLOT0, [((392, 80), 800)])
    expect(sim, homePage=1, homePages=2, homeEditing=True)
    assert home_json() == [["home", "calendar", "calculator", "store"], ["photos"]], home_json()
    assert (os.stat(saved).st_ino, os.stat(saved).st_mtime_ns) == written, \
        "home.json written for icons dropped where they were"
    sim.swipe(80, 160, 320, 160, 200)
    sim.advance(600)
    # Done on the empty page editing added leaves Home on the last grid page.
    sim.swipe(320, 160, 80, 160, 200)
    sim.advance(600)
    sim.swipe(320, 160, 80, 160, 200)
    sim.advance(600)
    expect(sim, homePage=2)
    sim.tap(*DONE)
    sim.advance(400)
    expect(sim, homeEditing=False, homePage=1, homeAllApps=False)
    sim.hold(*SLOT0, 700)

    # Done ends editing; icons open their apps again.
    sim.tap(*DONE)
    expect(sim, homeEditing=False, statusBar=True, homePages=2)
    sim.tap(*SLOT0)  # on the second page
    expect(sim, scene="app", app="photos")
    sim.key("home")
    sim.advance(600)

    # The dock's icons do not move, but a long press there edits too; the Home
    # button ends it and stays at Home.
    sim.hold(*DOCK["clock"], 700)
    expect(sim, homeEditing=True)
    sim.key("home")
    expect(sim, scene="home", homeEditing=False)
    # So does the home gesture, without raising StandBy.
    sim.hold(*SLOT0, 700)
    swipe_home(sim)
    sim.advance(600)
    expect(sim, scene="home", homeEditing=False, standbyTop=-300)
    # And a tap off the icons.
    sim.hold(*SLOT0, 700)
    sim.tap(200, 160)
    expect(sim, scene="home", homeEditing=False)
    # The finger that started editing, still down when it ends, opens nothing.
    sim.touch("down", *SLOT0)
    sim.advance(700)
    expect(sim, homeEditing=True)
    sim.key("home")
    sim.touch("up", *SLOT0)
    sim.advance(400)
    expect(sim, scene="home", homeEditing=False)
    # A press not yet long when Home is covered (here, locked) starts nothing.
    sim.touch("down", *SLOT0)
    sim.advance(200)
    sim.key("home")
    sim.advance(700)
    expect(sim, scene="standby", homeEditing=False)
    sim.touch("up", *SLOT0)
    sim.advance(400)
    swipe_home(sim)
    sim.advance(600)
    expect(sim, scene="home", homeEditing=False)
    # A tap on the empty page editing added ends editing; Home shows the last grid page.
    sim.hold(*SLOT0, 700)
    for _ in range(2):
        sim.swipe(320, 160, 80, 160, 200)
        sim.advance(600)
    expect(sim, homePage=2, homeEditing=True)
    sim.tap(200, 160)
    sim.advance(400)
    expect(sim, homeEditing=False, homePage=1, homePages=2)
    # A drag that has not let go is put back when editing ends under it.
    sim.hold(*SLOT0, 700)
    sim.touch("down", *SLOT0)
    sim.touch("move", 120, 120)
    sim.advance(100)
    sim.key("home")
    sim.touch("up", 120, 120)
    sim.advance(400)
    expect(sim, homeEditing=False)
    assert home_json() == [["home", "calendar", "calculator", "store"], ["photos"]], home_json()
    # With auto-lock off, editing left alone ends after 30 s, and the wobble with it.
    sim.hold(*SLOT0, 700)
    sim.advance(29000)
    expect(sim, homeEditing=True)
    sim.advance(1500)
    expect(sim, scene="home", homeEditing=False, statusBar=True)
    sim.perf(reset=True)
    sim.advance(5000)
    assert frames(sim) <= 1, f"{frames(sim)} frames in 5 s after editing ended"


def test_home_remove(sim):
    """While Home edits, what the store installed has a badge that removes it."""
    sim.request("set autolock 0")
    sim.advance(3000)  # online
    assert sim.request("store refresh") == "OK"
    sim.advance(3000)
    counter, badge = (154, 145), (131, 122)  # the sixth slot; its icon's corner is at (127, 118)
    sim.request("home")
    sim.advance(600)
    sim.hold(*SLOT0, 700)
    expect(sim, homeEditing=True)
    # An install that ends under a drag rebuilds the app table: the drag goes on.
    sim.touch("down", *SLOT0)
    sim.advance(60)
    sim.touch("move", 100, 61)
    sim.advance(100)
    assert sim.request("store install example.counter") == "OK"
    sim.advance(3000)
    expect(sim, storePhase="idle", storeFailure="none", storeInstalled="example.counter@1.0.0")
    for x in range(100, 247, 21):
        sim.touch("move", x, 61)
        sim.advance(20)
    sim.touch("up", *GRID["home"])
    sim.advance(500)
    assert home_json(REMOVE_STORAGE) == [["photos", "home", "calendar", "calculator", "store", "example.counter"]], \
        home_json(REMOVE_STORAGE)
    shot(sim, "home_edit_badge")
    # A built-in app has none: its corner is the icon's, and a tap there does nothing.
    sim.tap(SLOT0[0] - 23, SLOT0[1] - 23)
    expect(sim, overlay="none", homeEditing=True)
    # Cancel keeps it; Remove removes it, and its place closes up while Home edits on.
    sim.tap(*badge)
    expect(sim, overlay="modal")
    sim.tap(140, 185)
    sim.advance(400)
    expect(sim, overlay="none", storeInstalled="example.counter@1.0.0")
    # A question left open keeps editing past its 30 s, and the icons hold still under it.
    sim.tap(*badge)
    sim.advance(400)
    sim.perf(reset=True)
    sim.advance(35000)
    expect(sim, overlay="modal", homeEditing=True)
    assert frames(sim) <= 2, f"{frames(sim)} frames in 35 s under the question"
    sim.tap(140, 185)
    sim.advance(400)
    # One operation at a time: behind another, it says the store is busy.
    sim.request("workers hold")
    assert sim.request("store refresh") == "OK"
    sim.tap(*badge)
    sim.tap(265, 185)
    sim.advance(400)
    expect(sim, overlay="modal", storePhase="checking", storeInstalled="example.counter@1.0.0")
    shot(sim, "home_remove_busy")
    sim.tap(200, 185)  # OK
    sim.request("workers release")
    sim.advance(1000)
    expect(sim, overlay="none", storePhase="idle")
    # The store's index cannot be written (directories in its place): Home says so.
    index = {}
    for name in ("store-a", "store-b"):
        path = os.path.join(REMOVE_STORAGE, "data", name)
        if os.path.exists(path):
            with open(path, "rb") as f:
                index[path] = f.read()
            os.remove(path)
        os.makedirs(os.path.join(path, "x"))
    sim.tap(*badge)
    sim.tap(265, 185)
    sim.advance(2000)
    expect(sim, overlay="modal", storeFailure="storage", storeInstalled="example.counter@1.0.0", homeEditing=True)
    shot(sim, "home_remove_failed")
    sim.tap(200, 185)  # OK
    sim.advance(400)
    for name in ("store-a", "store-b"):
        path = os.path.join(REMOVE_STORAGE, "data", name)
        shutil.rmtree(path)
        if path in index:
            with open(path, "wb") as f:
                f.write(index[path])
    expect(sim, overlay="none")
    sim.tap(*badge)
    sim.tap(265, 185)
    sim.advance(2000)
    expect(sim, overlay="none", storeInstalled="", homeEditing=True)
    assert home_json(REMOVE_STORAGE) == [["photos", "home", "calendar", "calculator", "store"]], home_json(REMOVE_STORAGE)
    # An install under a finger that then lifts where it is: the drop was aimed
    # behind the last icon, and that is now the new app, not Store.
    sim.touch("down", *GRID["home"])  # Calendar, third now
    sim.advance(60)
    for i in range(1, 11):
        sim.touch("move", 246 + 92 * i // 10, 61 + 84 * i // 10)
        sim.advance(20)
    assert sim.request("store install example.counter") == "OK"
    sim.advance(3000)
    expect(sim, storePhase="idle", storeFailure="none", storeInstalled="example.counter@1.0.0", homeEditing=True)
    sim.touch("up", 338, 145)
    sim.advance(500)
    assert home_json(REMOVE_STORAGE) == [["photos", "home", "calculator", "store", "example.counter", "calendar"]], \
        home_json(REMOVE_STORAGE)
    assert sim.request("store remove example.counter") == "OK"
    sim.advance(2000)
    expect(sim, storeInstalled="", homeEditing=True)
    sim.tap(*DONE)
    sim.tap(*counter)  # nothing there now
    expect(sim, scene="home")


def test_home_gesture(sim):
    sim.request("open calendar")
    expect(sim, scene="app")
    # The home gesture scrubs: the app follows the finger as a card.
    sim.touch("down", 200, 297)
    sim.touch("move", 200, 270)
    sim.touch("move", 210, 200)
    expect(sim, scene="app", transitioning=True, statusBar=False)
    shot(sim, "home_gesture_scrub")
    sim.touch("move", 220, 120)
    shot(sim, "home_gesture_far")
    # Taken back down and released slowly, the app stays.
    sim.touch("move", 205, 250)
    sim.advance(200)
    sim.touch("move", 204, 262)
    sim.advance(200)
    sim.touch("up", 204, 262)
    sim.advance(500)
    expect(sim, scene="app", app="calendar", transitioning=False, statusBar=True)

    # A short flick is enough.
    sim.swipe(200, 297, 200, 230, 80)
    expect(sim, scene="home", suspended="calendar")
    # A drag along the bottom edge is not the gesture.
    sim.request("open calendar")
    sim.drag(100, 295, 300, 293)
    expect(sim, scene="app")
    # A swipe may begin where a finger lands, a little above the home indicator.
    sim.swipe(200, 272, 200, 170, 150)
    expect(sim, scene="home", suspended="calendar")
    sim.request("open calendar")
    expect(sim, scene="app")

    # From Home the same gesture raises StandBy from below, under the finger;
    # from StandBy it lifts it away.
    sim.key("home")
    sim.advance(500)
    sim.touch("down", 200, 297)
    sim.touch("move", 200, 270)
    sim.touch("move", 200, 240)
    expect(sim, scene="home", standbyShown=True, standbyTop=300 - 57)
    sim.touch("move", 200, 200)
    expect(sim, scene="home", standbyTop=300 - 97)
    shot(sim, "standby_raise")
    sim.advance(200)
    sim.touch("move", 200, 262)
    sim.advance(200)
    sim.touch("up", 200, 262)  # taken back down and let go slowly: it sinks away
    sim.advance(500)
    expect(sim, scene="home", standbyShown=False)
    # An app opened during the pull (the assistant) does not strand it: it stays
    # under the finger over the app and sinks when let go.
    sim.touch("down", 200, 297)
    sim.touch("move", 200, 270)
    sim.touch("move", 200, 240)
    sim.request("open calendar")
    sim.touch("move", 200, 230)
    expect(sim, scene="app", standbyTop=300 - 67)
    sim.advance(200)
    sim.touch("move", 200, 280)
    sim.advance(200)
    sim.touch("up", 200, 280)
    sim.advance(600)
    expect(sim, scene="app", app="calendar", standbyShown=False)
    sim.key("home")
    sim.advance(500)
    swipe_home(sim)
    expect(sim, scene="standby", statusBar=False, standbyTop=0)
    sim.touch("down", 200, 297)
    sim.touch("move", 200, 270)
    sim.touch("move", 200, 240)
    expect(sim, scene="standby", transitioning=False)
    shot(sim, "standby_lift")
    sim.advance(200)
    sim.touch("up", 200, 240)  # not far enough: it comes back down
    sim.advance(500)
    expect(sim, scene="standby")
    swipe_home(sim)
    expect(sim, scene="home")


def test_standby_caught(sim):
    # StandBy caught as it comes down over Home goes on from where the finger took
    # it; it does not first drop to the bottom and rise by the finger's 32 px alone.
    sim.key("home")
    expect(sim, scene="home")
    sim.settle(False)
    sim.key("home")
    sim.touch("down", 200, 297)
    top = sim.state()["standbyTop"]
    assert top < -32, top  # still coming down
    sim.touch("move", 200, 265)
    caught = sim.state()["standbyTop"]
    assert caught < -32 - 10, (top, caught)
    sim.advance(200)
    sim.touch("up", 200, 265)  # past a quarter of the screen: it goes
    sim.advance(600)
    expect(sim, scene="home", standbyShown=False)

    # Leaving, StandBy takes no taps: lifting away after the side button wakes Home,
    # a tap on the part it still covers reaches the icon under it.
    sim.key("side")
    sim.advance(500)
    expect(sim, scene="standby", standbyTop=0)
    sim.key("side")
    sim.touch("down", *GRID["calendar"])
    top = expect(sim, scene="home", standbyShown=True)["standbyTop"]
    assert top + 300 > GRID["calendar"][1], top  # it still covers the icon
    sim.touch("up", *GRID["calendar"])
    sim.advance(600)
    expect(sim, scene="app", app="calendar", standbyShown=False)

    # Rising after a pull from Home, the side button sends it back down: Home stays.
    sim.key("home")
    sim.advance(500)
    sim.touch("down", 200, 297)
    sim.touch("move", 200, 270)
    sim.touch("move", 200, 160)
    sim.touch("up", 200, 160)
    top = expect(sim, scene="standby")["standbyTop"]
    assert top > 0, top  # still rising
    sim.key("side")
    sim.advance(20)  # the press is read a frame later
    after = sim.state()["standbyTop"]
    assert after > top, (top, after)  # on its way down, not up across the screen
    sim.advance(600)
    expect(sim, scene="home", standbyShown=False)
    sim.settle(True)


def test_tap_while_opening(sim):
    # While an app grows from its icon, Home is still drawn under it but takes
    # no touch: a second tap must not open the icon under the finger.
    swipe_home(sim)
    expect(sim, scene="home")
    sim.settle(False)
    sim.tap(*GRID["calendar"])
    sim.advance(100)
    expect(sim, scene="app", app="calendar", transitioning=True)
    sim.tap(*GRID["photos"])
    sim.settle(True)
    sim.advance(600)
    expect(sim, scene="app", app="calendar", transitioning=False)


def test_tap_on_label(sim):
    # The label belongs to its icon to the last pixel: a tap on its lowest row
    # opens the app (the first-row icon ends at y 87, then the 4 px gap and the
    # 15 px label, y 92 to 106).
    swipe_home(sim)
    expect(sim, scene="home")
    sim.tap(GRID["photos"][0], 106)
    sim.advance(600)
    expect(sim, scene="app", app="photos")
    swipe_home(sim)


def test_home_flick_speed(sim):
    # A fast flick sends the card Home at the pace the finger was shrinking it,
    # sooner than the 300 ms zoom of the Home button.
    sim.request("open calendar")
    sim.advance(500)
    sim.settle(False)
    # Every console command plays two more frames (40 ms) after its own time.
    sim.swipe(200, 297, 200, 150, 60)
    sim.advance(200)
    expect(sim, scene="home", transitioning=False)
    sim.request("open calendar")
    sim.advance(500)
    sim.key("home")
    sim.advance(200)
    expect(sim, scene="home", transitioning=True)
    sim.settle(True)


def test_buttons(sim):
    sim.key("home")  # BOOT on StandBy: Home
    expect(sim, scene="home")
    sim.tap(*GRID["photos"])
    sim.key("home")
    expect(sim, scene="home", suspended="photos")
    sim.key("home")  # at Home: StandBy
    expect(sim, scene="standby")
    sim.key("side")  # wake: back to where the user was
    expect(sim, scene="home")
    sim.tap(*GRID["photos"])
    sim.key("side")
    expect(sim, scene="standby", app="", suspended="photos")
    sim.key("side")
    expect(sim, scene="app", app="photos")
    sim.key("side", long=True)
    expect(sim, overlay="assistant")
    sim.key("home")  # dismisses the assistant first
    expect(sim, overlay="none", scene="app")


def test_app_services(sim):
    sim.request("open calendar")
    sim.request("app alert")
    expect(sim, overlay="modal")
    shot(sim, "app_alert")
    sim.tap(200, 185)  # OK
    expect(sim, overlay="none")
    sim.request("app alert")
    sim.key("home")  # modals do not outlive the app's time in the foreground
    expect(sim, scene="home", overlay="none")

    sim.request("open photos")
    sim.request("app chrome hidden")
    expect(sim, statusBar=False, homeIndicator=False)
    shot(sim, "app_chrome_hidden")
    sim.request("app chrome shown")
    expect(sim, statusBar=True, homeIndicator=True)
    sim.request("app chrome hidden")
    swipe_home(sim)  # the gesture works without the indicator
    expect(sim, scene="home", statusBar=True)
    sim.tap(*GRID["photos"])
    expect(sim, scene="app", statusBar=True, homeIndicator=True)


def test_language(sim):
    sim.request("home")
    sim.request("set language en")
    shot(sim, "home_en")
    sim.tap(*DOCK["settings"])
    expect(sim, screen="Settings")
    shot(sim, "app_en")
    open_general(sim, "General")
    expect(sim, depth=2)
    # The app on screen is rebuilt from its root in the new language (Settings
    # names a route only for its Language page).
    sim.request("set language zh")
    expect(sim, scene="app", app="settings", screen="设置", depth=1)
    # A suspended app is closed.
    sim.key("home")
    sim.request("set language en")
    expect(sim, scene="home", suspended="")
    sim.request("standby 0")
    shot(sim, "standby_widgets_en")
    sim.request("standby 1 0")
    shot(sim, "standby_digital_en")
    sim.request("standby 1 2")
    shot(sim, "standby_world_en")
    sim.request("standby 2")
    shot(sim, "standby_photo_en")


# --- Overlays -------------------------------------------------------------------------


def test_live_activity(sim):
    sim.request("home")
    expect(sim, pill="")
    sim.request("inject timer 300")
    expect(sim, pill="timer")
    shot(sim, "pill_timer")
    sim.touch("down", *PILL)
    shot(sim, "pill_pressed")
    sim.touch("up", *PILL)
    sim.advance(400)
    expect(sim, scene="app", app="clock", pill="timer")
    shot(sim, "pill_in_app")

    sim.key("home")
    sim.request("inject radio")
    sim.advance(1500)
    seen = set()
    for _ in range(3):  # two activities take turns
        seen.add(sim.state()["pill"])
        sim.advance(4000)
    assert seen == {"timer", "music_note"}, seen
    while sim.state()["pill"] != "music_note":
        sim.advance(500)
    shot(sim, "pill_music")
    sim.tap(*PILL)
    expect(sim, scene="app", app="music")


def test_status_bar(sim):
    sim.request("set autolock 0")
    sim.request("home")
    sim.request("inject alarm 30")
    sim.request("set dnd true")
    shot(sim, "status_alarm_dnd")
    pull_control_center(sim)
    sim.tap(*CC_WIFI)
    sim.tap(40, 250)
    expect(sim, overlay="none", statusBar=True)
    shot(sim, "status_wifi_off")
    sim.request("battery 3300")
    # Going low says so once, through Do Not Disturb, within a minute (the level
    # follows a running average of the readings).
    for _ in range(60):
        sim.advance(1000)
        if sim.state()["overlay"] == "banner":
            break
    expect(sim, overlay="banner")
    shot(sim, "banner_battery_low")
    sim.advance(7000)
    expect(sim, overlay="none")
    shot(sim, "status_battery_low")
    # The bar belongs to Home and apps; StandBy and a cover have none.
    sim.request("open calendar")
    expect(sim, statusBar=True, homeIndicator=True)
    sim.request("standby 0")
    expect(sim, statusBar=False, homeIndicator=False)


def test_banner(sim):
    sim.request("home")
    sim.settle(False)
    sim.request("inject banner icon=timer 计时器|计时结束")
    sim.advance(120)
    shot(sim, "banner_dropping")
    sim.settle(True)
    sim.advance(400)
    expect(sim, overlay="banner", statusBar=False)
    shot(sim, "banner")
    sim.advance(3000)
    expect(sim, overlay="banner")
    sim.advance(1800)  # 4 s on screen, then it lifts out
    expect(sim, overlay="none", statusBar=True)

    # Swipe up to dismiss.
    sim.request("inject banner 软件更新|新版本可以安装")
    expect(sim, overlay="banner")
    shot(sim, "banner_plain")
    sim.swipe(200, 30, 200, 2, 120)
    expect(sim, overlay="none", scene="home")
    # A tap opens the app it came from.
    sim.request("inject banner icon=timer 计时器|计时结束")
    sim.tap(*BANNER)
    expect(sim, overlay="none", scene="app", app="clock")
    # Without one, a tap only dismisses.
    sim.request("inject banner 提示")
    shot(sim, "banner_one_line")
    sim.tap(*BANNER)
    expect(sim, overlay="none", app="clock")

    # Two queued banners follow each other.
    sim.request("inject banner 第一条|一")
    sim.request("inject banner 第二条|二")
    expect(sim, overlay="banner")
    sim.advance(4700)
    expect(sim, overlay="banner")
    sim.advance(4700)
    expect(sim, overlay="none")

    # Do Not Disturb drops what is not critical.
    sim.request("set dnd true")
    sim.request("inject banner 安静|不显示")
    expect(sim, overlay="none")
    sim.request("inject banner critical icon=battery 电量不足|请连接电源")
    expect(sim, overlay="banner")
    sim.advance(4700)
    sim.request("set dnd false")
    sim.request("inject banner 安静|已过时")  # the dropped one did not wait
    sim.advance(4700)
    expect(sim, overlay="none")

    # Over StandBy too.
    sim.request("standby 0")
    sim.request("inject banner icon=timer 计时器|计时结束")
    expect(sim, scene="standby", overlay="banner")
    shot(sim, "banner_standby")


def test_control_center(sim):
    sim.request("home")
    # It follows the finger from the top right.
    sim.touch("down", 340, 4)
    sim.touch("move", 340, 22)
    sim.touch("move", 340, 40)
    expect(sim, overlay="cc")
    shot(sim, "cc_pulling")
    sim.advance(200)
    sim.touch("up", 340, 40)  # short of a third, and not moving: it goes back
    sim.advance(600)
    expect(sim, overlay="none")
    sim.swipe(100, 4, 100, 170, 250)  # the left of the status bar is not the handle
    expect(sim, overlay="none")

    pull_control_center(sim)
    expect(sim, overlay="cc", scene="home")
    shot(sim, "cc")
    sim.tap(*GRID["calendar"])  # outside the panel: closes, and reaches nothing below
    expect(sim, overlay="none", scene="home")

    pull_control_center(sim)
    assert setting(sim, "wifi_on") == "1"
    sim.touch("down", *CC_WIFI)
    shot(sim, "cc_tile_pressed")
    sim.touch("up", *CC_WIFI)
    sim.advance(200)
    assert setting(sim, "wifi_on") == "0"
    sim.tap(*CC_WIFI)
    assert setting(sim, "wifi_on") == "1"
    sim.tap(*CC_DND)
    assert setting(sim, "dnd") == "1"
    sim.tap(*CC_LOW_POWER)
    assert setting(sim, "low_power") == "1"
    sim.tap(*CC_DARK)
    expect(sim, dark=True, overlay="cc")
    assert setting(sim, "appearance") == "1"
    shot(sim, "cc_dark_all_on")
    sim.tap(*CC_DARK)
    expect(sim, dark=False)
    sim.tap(*CC_DND)
    sim.tap(*CC_LOW_POWER)
    assert (setting(sim, "dnd"), setting(sim, "low_power")) == ("0", "0")

    # Volume: the slider tracks the finger.
    assert setting(sim, "volume") == "60"
    sim.drag(CC_VOLUME_X, 70, CC_VOLUME_X, CC_VOLUME_TOP - 10)
    assert setting(sim, "volume") == "100"
    sim.drag(CC_VOLUME_X, 30, CC_VOLUME_X, 170)
    assert setting(sim, "volume") == "0"
    shot(sim, "cc_volume_zero")
    sim.drag(CC_VOLUME_X, 110, CC_VOLUME_X, 72)
    assert 30 <= int(setting(sim, "volume")) <= 60
    expect(sim, overlay="cc")

    # Pushed up, it leaves.
    sim.swipe(200, 220, 200, 100, 150)
    expect(sim, overlay="none")

    # Shortcuts.
    pull_control_center(sim)
    sim.tap(*CC_TIMER)
    expect(sim, overlay="none", scene="app", app="clock")
    pull_control_center(sim)  # over an app too
    expect(sim, overlay="cc", scene="app")
    sim.key("home")  # the button closes it first
    expect(sim, overlay="none", scene="app")
    sim.key("home")
    pull_control_center(sim)
    sim.tap(*CC_ALARM)
    expect(sim, overlay="none", scene="app", app="clock")

    # The player appears while there is something to play.
    sim.request("inject radio")
    sim.advance(1500)
    pull_control_center(sim)
    expect(sim, overlay="cc", playing=True)
    shot(sim, "cc_player")
    sim.tap(*CC_PLAY)
    expect(sim, playing=False, overlay="cc")
    shot(sim, "cc_player_paused")
    sim.tap(*CC_PLAY)
    sim.advance(1500)
    expect(sim, playing=True)
    before = sim.state()["track"]
    sim.tap(*CC_NEXT)
    sim.advance(1500)
    assert sim.state()["track"] != before
    sim.tap(*CC_PREVIOUS)
    sim.advance(1500)
    expect(sim, track=before, overlay="cc")

    # Over StandBy.
    sim.tap(40, 250)
    sim.request("standby 2")
    pull_control_center(sim)
    expect(sim, scene="standby", overlay="cc")
    shot(sim, "cc_standby_photo")


def test_control_center_caught(sim):
    # Caught while it springs away, the panel goes on from where it is under
    # the finger: it does not jump back to rest first.
    sim.request("home")
    pull_control_center(sim)
    expect(sim, overlay="cc", ccOpen=100)
    # At rest, a push moves it with the finger from the first move.
    sim.touch("down", 200, 150)
    sim.touch("move", 200, 134)
    assert expect(sim, overlay="cc")["ccOpen"] < 95
    sim.touch("move", 200, 150)
    sim.touch("up", 200, 150)
    expect(sim, overlay="cc", ccOpen=100)
    sim.settle(False)
    sim.key("home")  # springs away
    sim.touch("down", 200, 150)  # below the panel, clear of its controls
    sim.advance(20)
    landed = sim.state()["ccOpen"]  # the spring runs on until the finger moves
    sim.touch("move", 200, 138)  # past the slop: the finger has it
    caught = sim.state()["ccOpen"]
    assert 5 < caught < landed < 90, (landed, caught)
    sim.touch("move", 200, 130)
    later = sim.state()["ccOpen"]
    assert caught - 10 < later < caught, (caught, later)
    sim.touch("up", 200, 130)
    sim.settle(True)
    sim.advance(600)
    expect(sim, overlay="none", ccOpen=0)


def test_assistant(sim):
    sim.request("home")
    sim.hold(*HOME_INDICATOR, 700)  # a finger resting on the home indicator
    expect(sim, overlay="assistant", scene="home")
    shot(sim, "assistant_connecting")
    sim.request("voice hello")
    shot(sim, "assistant_listening")
    sim.request("voice heard 今天天气怎么样")
    sim.request("voice say 深圳今天多云，气温二十三度，适合出门散步。")
    expect(sim, overlay="assistant")
    shot(sim, "assistant_speaking")
    sim.request("voice say 晚上会降到十八度，记得带一件外套；明天有小雨，出门请带伞，后天转晴。")
    shot(sim, "assistant_long_reply")
    # The reply is over and nobody speaks: the conversation ends, the plate leaves.
    sim.request("voice stop")
    sim.advance(22000)
    expect(sim, overlay="none")
    # A conversation that breaks says so, and that notice leaves by itself too.
    sim.key("side", long=True)
    sim.request("voice hello")
    sim.request("voice end")
    sim.advance(600)
    expect(sim, overlay="assistant")
    shot(sim, "assistant_interrupted")
    sim.advance(6000)
    expect(sim, overlay="none")

    # Over an app, by the side button; a tap outside the plate dismisses it.
    sim.request("open settings")
    sim.key("side", long=True)
    expect(sim, overlay="assistant", scene="app")
    sim.tap(200, 234)  # the plate is in the way of the rows below it
    expect(sim, overlay="assistant", depth=1)
    sim.tap(200, 60)
    expect(sim, overlay="none", depth=1)
    # Pushing the plate down dismisses it as well.
    sim.key("side", long=True)
    sim.drag(200, 200, 200, 280)
    expect(sim, overlay="none")
    # So does the home swipe, which then leaves the app where it is.
    sim.key("side", long=True)
    expect(sim, overlay="assistant")
    swipe_home(sim)
    expect(sim, overlay="none", scene="app")
    # From StandBy.
    sim.request("standby 1 0")
    sim.key("side", long=True)
    expect(sim, overlay="assistant", scene="standby")
    shot(sim, "assistant_standby")
    sim.key("home")
    expect(sim, overlay="none")

    # The wake word raises the plate as the button does, and the home button ends it.
    sim.request("open clock")
    sim.request("voice wake")
    sim.advance(300)
    expect(sim, overlay="assistant", scene="app")
    sim.key("home")
    expect(sim, overlay="none")
    # It is ignored while a timer rings.
    sim.request("inject ring timer")
    expect(sim, overlay="ringing")
    sim.request("voice wake")
    sim.advance(300)
    expect(sim, overlay="ringing")
    sim.tap(*RING_STOP_ONLY)
    sim.advance(1000)
    expect(sim, overlay="none")


def test_assistant_unbound(sim):
    sim.request("home")
    sim.key("side", long=True)
    sim.advance(1000)
    expect(sim, overlay="assistant")
    shot(sim, "assistant_binding")
    sim.tap(200, 60)
    expect(sim, overlay="none")


def test_ringing(sim):
    sim.request("open settings")
    open_general(sim)
    pull_control_center(sim)
    sim.request("inject ring timer")
    expect(sim, overlay="ringing", scene="app")  # Control Center gave way
    shot(sim, "ringing_timer")
    # Nothing goes around it: gestures, taps on what is below.
    swipe_home(sim)
    pull_control_center(sim)
    sim.swipe(3, 150, 220, 150, 250)
    sim.tap(200, 40)
    expect(sim, overlay="ringing", scene="app", depth=2)
    sim.tap(*RING_STOP_ONLY)
    expect(sim, overlay="none", scene="app", depth=2)

    sim.request("standby 0")
    sim.request("inject ring alarm")
    expect(sim, overlay="ringing", scene="standby")
    shot(sim, "ringing_alarm")
    sim.tap(*RING_SNOOZE)
    expect(sim, overlay="none")
    sim.advance(9 * 60 * 1000 + 2000)  # nine minutes later
    expect(sim, overlay="ringing")
    sim.tap(*RING_STOP)
    expect(sim, overlay="none", scene="standby")

    # The buttons: side snoozes, BOOT stops.
    sim.request("inject ring alarm")
    expect(sim, overlay="ringing")
    sim.key("side")
    expect(sim, overlay="none", scene="standby")
    sim.advance(9 * 60 * 1000 + 2000)
    expect(sim, overlay="ringing")
    sim.key("home")
    expect(sim, overlay="none", scene="standby")
    sim.advance(10 * 60 * 1000)
    expect(sim, overlay="none")


def test_auto_lock(sim):
    assert setting(sim, "autolock") == "60"
    sim.request("home")
    sim.advance(55000)
    expect(sim, scene="home")
    sim.tap(200, 150)  # any touch starts the minute again
    sim.advance(55000)
    expect(sim, scene="home")
    sim.advance(6000)
    expect(sim, scene="standby")

    sim.request("set autolock 30")
    sim.request("open calendar")
    sim.advance(31000)
    expect(sim, scene="standby", suspended="calendar")
    sim.key("side")
    expect(sim, scene="app", app="calendar")

    # Not under a resting finger, nor during a conversation.
    sim.touch("down", 200, 150)
    sim.advance(40000)
    expect(sim, scene="app")
    sim.touch("up", 200, 150)
    sim.key("side", long=True)
    sim.request("voice hello")
    for _ in range(4):
        sim.request("voice say 还在说话")
        sim.advance(10000)
    expect(sim, scene="app", overlay="assistant")
    sim.tap(200, 60)  # dismissed: the half minute starts from this touch
    sim.advance(25000)
    expect(sim, scene="app", overlay="none")
    sim.advance(6000)
    expect(sim, scene="standby")

    # One that ends by itself, long after the last touch, leaves the whole time too.
    sim.key("side")
    sim.key("side", long=True)
    sim.request("voice hello")
    for _ in range(4):
        sim.request("voice say 还在说话")
        sim.advance(10000)
    sim.request("voice stop")
    sim.request("voice end")
    sim.advance(5000)
    expect(sim, scene="app", overlay="none")

    sim.request("set autolock 0")  # never
    sim.request("home")
    sim.advance(10 * 60 * 1000)
    expect(sim, scene="home")


def press_row(sim, title):
    """Puts a finger on a row of the page showing; returns where."""
    reply = sim.request("row " + title).split()
    at = int(reply[2]), int(reply[3])
    sim.touch("down", *at)
    sim.advance(100)
    return at


def test_key_interrupts_a_touch(sim):
    """The side key while a finger drags or presses: the gesture ends there, and
    what the screen shows afterwards answers to touches."""
    sim.settle(False)
    sim.request("open settings")
    sim.advance(1000)

    # The app half way up to Home.
    sim.touch("down", 200, 292)
    for y in range(280, 170, -10):
        sim.touch("move", 200, y)
        sim.advance(15)
    sim.key("side")
    sim.advance(700)
    expect(sim, scene="standby")
    sim.touch("up", 200, 170)
    sim.advance(300)
    sim.key("side")
    sim.advance(1500)
    expect(sim, scene="app", app="settings", transitioning=False)
    open_general(sim)
    sim.advance(600)
    expect(sim, screen="通用", depth=2)

    # Half way back to the screen before.
    sim.touch("down", 3, 150)
    for x in range(15, 180, 15):
        sim.touch("move", x, 150)
        sim.advance(15)
    sim.key("side")
    sim.advance(700)
    sim.touch("up", 170, 150)
    sim.advance(300)
    sim.key("side")
    sim.advance(1500)
    expect(sim, scene="app", screen="通用", depth=2, transitioning=False)
    sim.tap(24, 38)
    sim.advance(800)
    expect(sim, screen="设置", depth=1)

    # A row under the finger does not open behind StandBy.
    at = press_row(sim, "通用")
    sim.key("side")
    sim.advance(700)
    sim.touch("up", *at)
    sim.advance(500)
    sim.key("side")
    sim.advance(1000)
    expect(sim, scene="app", screen="设置", depth=1)


def test_route_closes_what_is_open(sim):
    """A route opened while the app shows a modal: the modal goes with the screen it belongs to."""
    sim.request("open clock alarm")
    sim.advance(600)
    sim.tap(376, 38)  # a new alarm
    sim.advance(800)
    expect(sim, overlay="modal")
    sim.request("open clock timer")
    sim.advance(800)
    expect(sim, app="clock", overlay="none", clock_tab="timer")


def test_banner_follows_the_finger(sim):
    sim.request("home")
    sim.advance(600)
    sim.settle(False)
    sim.request("inject banner icon=timer 计时器|计时结束")
    sim.advance(600)
    # Held, it stays past its time; let go where it was, it stays on a while and leaves.
    sim.touch("down", *BANNER)
    sim.advance(6000)
    expect(sim, overlay="banner")
    for y in range(BANNER[1], 150, 10):
        sim.touch("move", BANNER[0], y)
        sim.advance(15)
    sim.touch("up", BANNER[0], 150)
    sim.advance(400)
    expect(sim, overlay="banner", scene="home")  # dragged down is no tap
    sim.advance(6000)
    expect(sim, overlay="none", scene="home")


def test_dark(sim):
    sim.request("home")
    sim.request("set appearance 1")
    expect(sim, dark=True)
    shot(sim, "home_dark")
    sim.request("standby 0")
    shot(sim, "standby_widgets_dark")
    sim.request("standby 2")
    shot(sim, "standby_photo_dark")  # the photograph stays positive
    sim.request("set appearance 0")
    expect(sim, dark=False)
    sim.request("set appearance 2")  # automatic: it is 21:41, after sunset
    expect(sim, dark=True)


def test_setup(sim):
    expect(sim, scene="setup", screen="Hello", statusBar=False, homeIndicator=False)
    shot(sim, "setup_hello_zh")
    sim.advance(2400)
    shot(sim, "setup_hello_en")
    # Nothing leaves setup.
    sim.key("home")
    sim.key("side")
    swipe_home(sim)
    pull_control_center(sim)
    assert sim.command("open calendar")[-1].startswith("ERR")
    expect(sim, scene="setup", screen="Hello", overlay="none")

    sim.tap(*SETUP_ACTION)
    expect(sim, screen="语言 / Language")
    shot(sim, "setup_language")
    sim.tap(*SETUP_ENGLISH)
    assert setting(sim, "language") == "en"
    expect(sim, scene="setup", screen="Wi-Fi")
    sim.swipe(3, 150, 220, 150, 250)  # back, to choose again
    expect(sim, screen="语言 / Language")
    shot(sim, "setup_language_en")
    sim.tap(*SETUP_CHINESE)
    assert setting(sim, "language") == "zh"
    expect(sim, screen="无线局域网")
    sim.advance(3000)  # the scan
    shot(sim, "setup_wifi")

    sim.tap(*SETUP_NETWORKS["Office-5G"])  # secured: asks for the password
    shot(sim, "setup_wifi_password")
    sim.tap(40, 18)  # Cancel: Setup has no status bar, so the bar is at the top
    sim.advance(500)
    expect(sim, scene="setup", screen="无线局域网")
    sim.tap(*SETUP_NETWORKS["Cafe Guest"])  # open: joins
    shot(sim, "setup_wifi_joining")
    sim.advance(3000)
    shot(sim, "setup_wifi_connected")
    sim.tap(*SETUP_BAR_RIGHT)  # "Next"
    expect(sim, screen="完成")
    shot(sim, "setup_done")
    assert setting(sim, "setup_done") == "0"
    sim.tap(*SETUP_ACTION)
    expect(sim, scene="home", statusBar=True)
    assert setting(sim, "setup_done") == "1"
    shot(sim, "setup_finished_home")
    sim.key("home")
    expect(sim, scene="standby")


def test_setup_skip(sim):
    sim.tap(*SETUP_ACTION)
    sim.tap(*SETUP_ENGLISH)
    sim.advance(3000)
    shot(sim, "setup_wifi_en")
    sim.tap(*SETUP_BAR_RIGHT)  # "Skip"
    expect(sim, screen="Done")
    shot(sim, "setup_done_en")
    # An alarm still rings during setup.
    sim.request("inject ring timer")
    expect(sim, overlay="ringing", scene="setup")
    sim.tap(*RING_STOP_ONLY)
    expect(sim, overlay="none", scene="setup")
    sim.tap(*SETUP_ACTION)
    expect(sim, scene="home")
    shot(sim, "setup_finished_home_en")


# --- Idle ------------------------------------------------------------------------------


def test_boot_on_analog_face(sim):
    # The analog face asks when the last touch was while the shell is being built.
    expect(sim, scene="standby", standbyPage=1, standbyFace=1)
    shot(sim, "boot_analog")


def test_idle(sim):
    sim.request("set autolock 0")
    sim.advance(3000)  # the page dots leave
    assert_idle(sim, "StandBy widgets")
    # The assistant's state changes while no one talks to it: nothing shows it.
    to_minute_start(sim)
    sim.perf(reset=True)
    sim.request("set asst_on 0")
    sim.advance(2000)
    sim.request("set asst_on 1")
    sim.advance(2000)
    assert frames(sim) == 0, f"{frames(sim)} frames for an assistant nobody sees"
    sim.request("standby 1 0")
    sim.advance(3000)
    assert_idle(sim, "StandBy digital")
    sim.request("standby 2")
    sim.advance(3000)
    assert_idle(sim, "StandBy photo")

    # The analog face runs a seconds hand for 30 s after a touch, then rests.
    sim.request("standby 1 1")
    sim.tap(200, 150)
    sim.perf(reset=True)
    sim.advance(10000)
    assert 9 <= frames(sim) <= 11, frames(sim)
    shot(sim, "standby_analog_seconds")
    sim.advance(25000)
    shot(sim, "standby_analog_rest")
    assert_idle(sim, "StandBy analog")

    sim.request("home")
    sim.advance(1000)
    assert_idle(sim, "Home")
    sim.request("open settings")
    sim.advance(1000)
    assert_idle(sim, "an app")
    pull_control_center(sim)
    sim.advance(1000)
    assert_idle(sim, "Control Center")


TESTS = [
    (test_standby_pages, ()),
    (test_standby_widgets, ()),
    (test_standby_status_line, ()),
    (test_standby_low_battery, ()),
    (test_home_and_apps, ()),
    (test_home_all_apps, ()),
    (test_home_edit, ("--storage", EDIT_STORAGE)),
    (test_home_remove, ("--storage", REMOVE_STORAGE)),
    (test_home_gesture, ()),
    (test_standby_caught, ()),
    (test_tap_while_opening, ()),
    (test_tap_on_label, ()),
    (test_home_flick_speed, ()),
    (test_buttons, ()),
    (test_app_services, ()),
    (test_language, ()),
    (test_live_activity, ()),
    (test_status_bar, ()),
    (test_banner, ()),
    (test_control_center, ()),
    (test_control_center_caught, ()),
    (test_assistant, ()),
    (test_assistant_unbound, ("--unbound",)),
    (test_ringing, ()),
    (test_auto_lock, ()),
    (test_key_interrupts_a_touch, ()),
    (test_route_closes_what_is_open, ()),
    (test_banner_follows_the_finger, ()),
    (test_dark, ()),
    (test_setup, ("--fresh",)),
    (test_setup_skip, ("--fresh",)),
    (test_idle, ()),
    (test_boot_on_analog_face, ("--setting", "sb_page=1", "--setting", "sb_face=1")),
]


def main():
    wanted = set(sys.argv[1:])
    if not wanted:
        shutil.rmtree(SHOTS, ignore_errors=True)
    os.makedirs(SHOTS, exist_ok=True)
    ran = 0
    for test, flags in TESTS:
        if wanted and test.__name__ not in wanted:
            continue
        with Sim(args=list(flags)) as sim:
            test(sim)
        print(f"ok  {test.__name__}")
        ran += 1
    assert ran == (len(wanted) or len(TESTS)), "unknown test name"
    print(f"{ran} tests passed; captures in {os.path.relpath(SHOTS, ROOT)}")


if __name__ == "__main__":
    main()
