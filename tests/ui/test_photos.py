#!/usr/bin/env python3
"""Scenario test of the Photos app against the simulator.

    tools/env.sh python3 tests/ui/test_photos.py

Drives the grid, the viewer, the action sheet and the slideshow, asserts on the
app's fields in `state` (prefix photos_), and writes captures to
build/host/shots/photos/ for review. The simulator keeps its card in the
directory given with --storage, so the test makes one of its own and copies the
fixture pictures into it.
"""
import glob
import os
import shutil
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, "tools"))
from simctl import Sim  # noqa: E402

SHOTS = os.path.join(ROOT, "build", "host", "shots", "photos")
FIXTURES = os.path.join(ROOT, "tests", "fixtures", "photos")

BUILT_IN = 8
# In the order the library lists them (natural order of the file names).
CARD = ["12mp.jpg", "baseline.jpg", "not_a_picture.jpg", "progressive.jpg", "rgb.png", "turned.jpg"]
BROKEN = BUILT_IN + CARD.index("not_a_picture.jpg")

BACK = (24, 38)
ACTIONS = (376, 38)
CENTRE = (200, 150)
# The action sheet over the viewer: two options above the Cancel capsule.
USE_ON_STANDBY = (200, 184)
SLIDESHOW = (200, 224)
CANCEL = (200, 272)
SLIDE_MS = 4000


def cell(index, scroll=0):
    """Centre of thumbnail `index` on screen: 100 x 75 cells, 25 px gutters, under
    the large title (status bar 20, bar 36, title 40, 8 of padding)."""
    return 25 + (index % 3) * 125 + 50, 104 + (index // 3) * 100 + 37 - scroll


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


def card_dir(tmp):
    return os.path.join(tmp, "sd", "photos")


def fill_card(tmp):
    os.makedirs(card_dir(tmp), exist_ok=True)
    for name in CARD:
        shutil.copy(os.path.join(FIXTURES, name), card_dir(tmp))


def open_actions(sim):
    if not sim.state()["photos_chrome"]:
        sim.tap(*CENTRE)
    sim.tap(*ACTIONS)
    expect(sim, overlay="modal")


def test_grid(sim, tmp):
    sim.request("open photos")
    expect(sim, app="photos", screen="照片", depth=1, photos_view="grid", photos_count=BUILT_IN, photos_empty=False,
           photos_scroll=0)
    shot(sim, "grid")
    assert idle_frames(sim) == 0, "the grid redraws while idle"

    sim.touch("down", *cell(4))
    shot(sim, "grid_pressed")
    sim.touch("up", *cell(4))
    expect(sim, photos_view="viewer", photos_index=4)
    sim.tap(*CENTRE)
    sim.tap(*BACK)
    expect(sim, photos_view="grid", depth=1)

    # A card put in while the app is away is found when it comes back.
    sim.request("home")
    fill_card(tmp)
    sim.request("open photos")
    expect(sim, photos_count=BUILT_IN + len(CARD))
    sim.swipe(200, 250, 200, 60)
    state = sim.state()
    assert state["photos_scroll"] > 150, state["photos_scroll"]
    shot(sim, "grid_card")  # the title has collapsed into the bar; one file is not a picture
    assert idle_frames(sim) == 0, "the scrolled grid redraws while idle"
    # A tap in a gutter opens nothing.
    sim.tap(12, 150)
    expect(sim, photos_view="grid")
    sim.swipe(200, 100, 200, 290)
    sim.swipe(200, 100, 200, 290)
    expect(sim, photos_scroll=0)


def test_open_and_chrome(sim):
    # The picture grows out of its thumbnail over the grid.
    frames = os.path.join(SHOTS, "open")
    shutil.rmtree(frames, ignore_errors=True)
    sim.record(frames, 320)
    sim.tap(*cell(1))
    state = expect(sim, photos_view="viewer", photos_index=1, photos_id="builtin:kanbara", depth=2,
                   photos_chrome=False, photos_loaded=True, statusBar=False, homeIndicator=False, screen="蒲原 夜之雪")
    assert len(os.listdir(frames)) >= 10, "the opening zoom was not animated"
    shot(sim, "viewer")
    assert idle_frames(sim) == 0, "the viewer redraws while idle"

    sim.tap(*CENTRE)
    expect(sim, photos_chrome=True, statusBar=True, homeIndicator=True)
    shot(sim, "viewer_chrome")
    assert idle_frames(sim) == 0
    sim.tap(*CENTRE)
    expect(sim, photos_chrome=False, statusBar=False)
    return state


def test_swipe(sim):
    # A flick turns the page either way.
    sim.swipe(300, 150, 100, 150, 200)
    expect(sim, photos_index=2, photos_offset=0, screen="大桥安宅骤雨")
    sim.swipe(100, 150, 300, 150, 200)
    expect(sim, photos_index=1, photos_offset=0)

    # The picture follows the finger; a short drag falls back, a long one turns.
    sim.touch("down", 300, 150)
    for x in range(290, 199, -10):
        sim.touch("move", x, 150)
    assert sim.state()["photos_offset"] == -100
    shot(sim, "viewer_dragging")
    sim.advance(200)  # the finger rests: no flick
    sim.touch("up", 200, 150)
    expect(sim, photos_index=1, photos_offset=0)
    sim.drag(350, 150, 80, 150, 600)
    expect(sim, photos_index=2, photos_offset=0)
    sim.drag(80, 150, 350, 150, 600)
    expect(sim, photos_index=1)

    # Past the first picture the drag stretches and springs back.
    sim.swipe(100, 150, 300, 150, 200)
    expect(sim, photos_index=0)
    sim.touch("down", 100, 150)
    for x in range(110, 301, 10):
        sim.touch("move", x, 150)
    offset = sim.state()["photos_offset"]
    assert 0 < offset < 150, offset
    shot(sim, "viewer_first_stretched")
    sim.touch("up", 300, 150)
    expect(sim, photos_index=0, photos_offset=0)
    sim.swipe(100, 150, 300, 150, 200)
    expect(sim, photos_index=0, photos_offset=0)
    sim.swipe(300, 150, 100, 150, 200)
    expect(sim, photos_index=1)


def test_use_on_standby(sim):
    assert sim.request("get sb_photo").split()[1:] == [], "a StandBy picture is already chosen"
    open_actions(sim)
    shot(sim, "actions")
    sim.tap(*CANCEL)
    expect(sim, overlay="none", photos_toast="")
    open_actions(sim)
    sim.tap(*USE_ON_STANDBY)
    expect(sim, overlay="none", photos_toast="已设为待机照片", photos_chrome=True)
    assert sim.request("get sb_photo").split()[1] == "builtin:kanbara"
    shot(sim, "viewer_standby_set")  # the toast, and the mark beside the counter
    sim.advance(2000)
    expect(sim, photos_toast="")
    assert idle_frames(sim) == 0

    # StandBy's photo page shows it, and the app comes back as it was left.
    sim.request("standby 2")
    expect(sim, scene="standby", standbyPage=2)
    shot(sim, "standby_photo")
    sim.request("open photos")
    expect(sim, scene="app", photos_view="viewer", photos_index=1, photos_chrome=True, statusBar=True)
    sim.tap(*CENTRE)
    sim.request("home")
    sim.request("open photos")
    expect(sim, photos_chrome=False, statusBar=False)


def test_slideshow(sim):
    total = BUILT_IN + len(CARD)
    open_actions(sim)
    sim.tap(*SLIDESHOW)
    expect(sim, photos_slideshow=True, photos_chrome=False, statusBar=False, photos_index=1)
    sim.advance(SLIDE_MS - 500)
    expect(sim, photos_index=1)
    sim.settle(False)
    sim.advance(700)
    shot(sim, "slideshow_turning")
    sim.settle(True)
    sim.advance(400)
    expect(sim, photos_index=2, photos_offset=0)
    # It keeps the device awake well past the auto-lock time, and goes round.
    assert sim.request("get autolock").split()[1] == "60"
    sim.advance(SLIDE_MS * (total - 2))
    expect(sim, scene="app", photos_slideshow=True, photos_index=0)
    sim.advance(SLIDE_MS * total)
    expect(sim, scene="app", photos_index=0)
    # A tap stops it and brings the controls back.
    sim.tap(*CENTRE)
    expect(sim, photos_slideshow=False, photos_chrome=True, photos_index=0)
    sim.advance(SLIDE_MS * 2)
    expect(sim, photos_index=0)
    # Leaving the app stops it too.
    open_actions(sim)
    sim.tap(*SLIDESHOW)
    sim.request("home")
    sim.request("open photos")
    expect(sim, photos_slideshow=False)
    sim.advance(SLIDE_MS * 2)
    expect(sim, photos_index=0, photos_view="viewer")


def test_card_pictures(sim, tmp):
    if not sim.state()["photos_chrome"]:
        sim.tap(*CENTRE)
    sim.tap(*BACK)
    expect(sim, photos_view="grid", depth=1, statusBar=True)
    sim.swipe(200, 250, 200, 60)
    scroll = sim.state()["photos_scroll"]
    first = BUILT_IN + CARD.index("baseline.jpg")
    sim.tap(*cell(first, scroll))
    expect(sim, photos_view="viewer", photos_index=first, photos_id="sd:baseline.jpg", photos_loaded=True,
           screen="baseline")
    sim.tap(*CENTRE)
    shot(sim, "viewer_card")
    sim.swipe(300, 150, 100, 150, 200)
    expect(sim, photos_index=BROKEN, photos_loaded=False, photos_failed=True)
    shot(sim, "viewer_unreadable")
    assert idle_frames(sim) == 0, "an unreadable picture keeps redrawing"

    # Back by the edge swipe; the grid has followed the viewer.
    sim.swipe(300, 150, 100, 150, 200)
    sim.swipe(2, 150, 300, 150, 250)
    state = expect(sim, photos_view="grid", depth=1, statusBar=True)
    assert state["photos_scroll"] > 0

    # The card is taken out while its picture is showing: back to the grid.
    sim.tap(*cell(first + 2, state["photos_scroll"]))
    expect(sim, photos_view="viewer", photos_index=first + 2)
    sim.request("home")
    shutil.rmtree(card_dir(tmp))
    sim.request("open photos")
    sim.advance(500)
    expect(sim, photos_view="grid", photos_count=BUILT_IN, depth=1, statusBar=True)
    sim.request("home")
    fill_card(tmp)
    sim.request("open photos")
    sim.swipe(200, 100, 200, 290)
    sim.swipe(200, 100, 200, 290)
    expect(sim, photos_count=BUILT_IN + len(CARD), photos_scroll=0)


def test_dark(sim):
    """Dark appearance inverts the frame, but a photograph stays positive."""
    sim.tap(*cell(0))
    light = sim.frame()
    sim.request("set appearance 1")
    sim.advance(200)
    expect(sim, dark=True, photos_view="viewer")
    assert sim.frame() == light, "the picture is not the same in dark appearance"
    sim.tap(*CENTRE)
    shot(sim, "dark_viewer_chrome")
    sim.tap(*BACK)
    shot(sim, "dark_grid")
    sim.request("set appearance 0")
    sim.advance(200)


def test_english(sim):
    sim.request("set language en")
    sim.advance(200)
    expect(sim, app="photos", screen="Photos", photos_view="grid")
    shot(sim, "en_grid")
    sim.swipe(200, 250, 200, 60)
    shot(sim, "en_grid_card")
    sim.swipe(200, 100, 200, 290)
    sim.swipe(200, 100, 200, 290)
    sim.tap(*cell(5))
    sim.tap(*CENTRE)
    expect(sim, screen="The Flammarion Engraving")
    shot(sim, "en_viewer_chrome")
    sim.tap(*ACTIONS)
    shot(sim, "en_actions")
    sim.tap(*USE_ON_STANDBY)
    expect(sim, photos_toast="Set as StandBy Photo")
    shot(sim, "en_viewer_standby_set")
    sim.request("set language zh")
    sim.advance(200)


def main():
    # Only this test's own captures are replaced: other files here are not its to delete.
    for old in glob.glob(os.path.join(SHOTS, "*.png")):
        os.remove(old)
    tmp = tempfile.mkdtemp(prefix="photos-ui-")
    try:
        with Sim(args=["--storage", tmp]) as sim:
            test_grid(sim, tmp)
            test_open_and_chrome(sim)
            test_swipe(sim)
            test_use_on_standby(sim)
            test_slideshow(sim)
            test_card_pictures(sim, tmp)
            test_dark(sim)
            test_english(sim)
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    print("photos: ok, shots in", SHOTS)


if __name__ == "__main__":
    main()
