#!/usr/bin/env python3
"""End-to-end test of the firmware on the board, over the USB debug console.

    tools/env.sh python tests/board/test_board.py [--alarm] [step ...]

(tools/env.sh runs it in the project's container, which has pyserial and the
serial port.) The board must have been set up once: joined to Wi-Fi, past the
welcome screens. The test restarts it, walks the shell and every app with
touches and the console's test hooks, and reads the board's own diagnostics.
A board without the counter app gets it from the store. Each step passes or
fails by itself; captures go to build/board/shots/ and are meant to be looked
at.

--alarm also rings a real alarm, which takes up to a minute and leaves a
switched-off alarm named "Test" in the Clock app's list.
"""
import json
import os
import sys
import time
import zlib

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, "tools"))
from board import Board  # noqa: E402
from devctl import CommandError, write_png  # noqa: E402

SHOTS = os.path.join(ROOT, "build", "board", "shots")

APPS = ["calendar", "photos", "home", "calculator", "clock", "weather", "music", "store", "settings"]
# Home: the first icon, top left (DESIGN.md).
ICON_CALENDAR = (62, 61)
# Control Center at rest (the same places as in tests/ui/test_shell.py).
CC_DND, CC_DARK, CC_LOW_POWER = (246, 42), (190, 98), (246, 98)
RING_STOP_ONLY, RING_STOP = (200, 236), (284, 236)

# Least internal RAM the firmware may ever have had free, and least PSRAM free
# now. TLS and the Wi-Fi driver need tens of kilobytes of internal RAM at once.
INTERNAL_FLOOR = 32 * 1024
PSRAM_FLOOR = 4 * 1024 * 1024
# The installed app step_memory runs, installed from the store when the board does not have it.
INSTALLED_APP = "example.counter"


def shot(board, name):
    """Saves a capture and returns its CRC, by which captures are compared."""
    pixels = board.frame()
    os.makedirs(SHOTS, exist_ok=True)
    write_png(os.path.join(SHOTS, name + ".png"), pixels)
    return zlib.crc32(pixels)


def stat(board):
    return json.loads(board.request("stat").split(" ", 1)[1])


def setting(board, key):
    return board.request(f"get {key}").split(" ", 1)[1]


def wait_state(board, timeout=4.0, **want):
    """Waits until `state` has the wanted fields and the UI is at rest."""
    deadline = time.monotonic() + timeout
    while True:
        state = board.state()
        if all(state.get(k) == v for k, v in want.items()) and not state["animating"] and not state["transitioning"]:
            return state
        assert time.monotonic() < deadline, f"expected {want}, got {state}"
        time.sleep(0.2)


def worker_reply(board, line, timeout=15.0):
    """For commands that answer from a worker thread, some time after the line was read."""
    reply = board.command(line, until=lambda text: text.split(" ", 1)[0] in ("OK", "ERR"), timeout=timeout)
    assert reply[-1].startswith("OK"), f"{line!r}: {reply[-1]}"
    return reply[-1][3:]


def step_boot(board):
    """A restart ends in StandBy, with the panel and the touch controller sound."""
    board.serial.write(b"reboot\n")
    time.sleep(1.0)
    version = board.wait_ready(30.0)
    print("   ", version)
    wait_state(board, timeout=10.0, scene="standby", overlay="none")
    s = stat(board)
    assert s["display_selftest"] == 1 and s["display_errors"] == 0, s
    # The controller misses a poll or two while it starts, and the odd one later;
    # the driver rides over those.
    assert s["touch_present"] == 1 and s["touch_errors"] <= 3 + s["touch_polls"] // 100, s
    shot(board, "01_standby")


def step_network(board):
    """Wi-Fi joins with the stored network, and the clock agrees with this machine's."""
    deadline = time.monotonic() + 40.0
    while (s := stat(board))["wifi"] != "connected":
        assert time.monotonic() < deadline, f"Wi-Fi is {s['wifi']} 40 s after the restart"
        time.sleep(1.0)
    print("    rssi", s["wifi_rssi"], "dBm")
    deadline = time.monotonic() + 20.0
    while abs((s := stat(board))["epoch"] - time.time()) > 5:
        assert time.monotonic() < deadline, f"the board's clock is {s['epoch'] - time.time():+.0f} s from this machine's"
        time.sleep(1.0)


def step_sensors(board):
    # Right after Wi-Fi comes up both workers are busy with the first fetches.
    reading = json.loads(worker_reply(board, "sense", timeout=45.0))
    print("   ", reading)
    assert -10 < reading["temperature_c"] < 60 and reading["temperature_c"] != 0, reading
    assert 1 < reading["humidity"] <= 100, reading
    assert 2500 < reading["battery_mv"] < 5000, reading


def step_home(board):
    """The home gesture from StandBy, and an icon opens its app."""
    board.request("standby 0")
    wait_state(board, scene="standby")
    standby = shot(board, "01_standby")
    board.swipe(200, 297, 200, 140, 200)
    wait_state(board, scene="home", app="")
    home = shot(board, "02_home")
    assert home != standby, "Home looks like StandBy"
    board.tap(*ICON_CALENDAR)
    wait_state(board, scene="app", app="calendar")
    board.key("home")
    wait_state(board, scene="home")


def step_apps(board):
    """Every registered app opens and draws something of its own."""
    board.request("home")
    wait_state(board, scene="home")
    seen = {shot(board, "02_home")}
    for index, app in enumerate(APPS):
        board.request(f"open {app}")
        if app == "store":
            # Opening it checks the catalog, whose spinner turns until GitHub answers: stop that.
            time.sleep(1.0)
            board.request("store cancel")
            wait_state(board, timeout=30.0, storePhase="idle")
        state = wait_state(board, scene="app", app=app, depth=1)
        crc = shot(board, f"1{index}_{app}")
        assert crc not in seen, f"{app} looks like an earlier screen"
        seen.add(crc)
        print(f"    {app}: {state['screen']}")
        board.request("home")
        wait_state(board, scene="home")


def step_control_center(board):
    """Pulled down from the top right; its tiles change the settings they stand for."""
    board.request("home")
    wait_state(board, scene="home")
    plain = shot(board, "02_home")
    board.swipe(340, 4, 340, 170, 250)
    wait_state(board, overlay="cc")
    assert shot(board, "20_control_center") != plain
    # Not the Wi-Fi tile: the steps after this one need the connection.
    for key, tile in (("dnd", CC_DND), ("low_power", CC_LOW_POWER)):
        before = setting(board, key)
        board.tap(*tile)
        assert setting(board, key) != before, f"the {key} tile changed nothing"
        board.tap(*tile)
        assert setting(board, key) == before
    assert board.state()["dark"] is False
    board.tap(*CC_DARK)
    wait_state(board, dark=True, overlay="cc")
    shot(board, "21_control_center_dark")
    board.tap(*CC_DARK)
    wait_state(board, dark=False, overlay="cc")
    board.request("cc")
    wait_state(board, overlay="none")


def step_dark(board):
    """Dark appearance inverts what is on screen."""
    board.request("open settings")
    wait_state(board, scene="app", app="settings")
    light = shot(board, "30_settings_light")
    board.request("set appearance 1")
    wait_state(board, dark=True)
    time.sleep(0.5)
    dark = shot(board, "31_settings_dark")
    board.request("set appearance 0")
    wait_state(board, dark=False)
    assert dark != light, "dark appearance changed nothing on screen"
    board.request("home")
    wait_state(board, scene="home")


def step_banner(board):
    board.request("home")
    wait_state(board, scene="home")
    board.request("inject banner Board test|A banner from tests/board")
    wait_state(board, overlay="banner")
    shot(board, "40_banner")
    wait_state(board, timeout=10.0, overlay="none")


def ring(board, kind, stop, name):
    board.request("home")
    wait_state(board, scene="home")
    wait_ms = int(board.request(f"inject ring {kind}").split()[1])
    wait_state(board, timeout=wait_ms / 1000.0 + 5.0, overlay="ringing")
    shot(board, name)
    board.tap(*stop)
    wait_state(board, overlay="none")


def step_ring(board):
    """A timer runs out: the ringing screen, with its sound, until Stop."""
    ring(board, "timer", RING_STOP_ONLY, "50_timer_ringing")


def step_alarm(board):
    ring(board, "alarm", RING_STOP, "51_alarm_ringing")


def step_audio(board):
    """The speaker path takes a sound, and the microphone delivers samples."""
    board.request("tone 300")
    level = json.loads(worker_reply(board, "mic 800"))
    print("   ", level)
    assert level["level_peak"] > 0.0005, "the microphone reads silence"


def step_idle(board):
    """A screen with nothing changing presents no frames."""
    board.request("standby 0")
    wait_state(board, scene="standby", overlay="none")
    # Keep clear of the minute, when the clock redraws.
    seconds = stat(board)["epoch"] % 60
    if seconds > 47:
        time.sleep(62 - seconds)
    time.sleep(4.0)  # the page dots fade two seconds after StandBy appears
    board.perf(reset=True)
    time.sleep(5.0)
    frames = board.perf()["frames"]
    assert frames == 0, f"{frames} frames presented while idle"


def install_from_store(board):
    """Installs INSTALLED_APP from the store, the way the Store app does."""
    for line in ("store refresh", f"store install {INSTALLED_APP}"):
        board.request(line)
        # The store gives up on a file only after kGiveUpMs (180 s) without a byte (svc/store.cpp).
        state = wait_state(board, timeout=600.0, storePhase="idle")
        assert state["storeFailure"] == "none", f"{line!r}: {state['storeFailure']}"
    print(f"    installed {INSTALLED_APP} from the store: {state['storeInstalled']}")


def open_installed_app(board):
    """Opens INSTALLED_APP, from the store if the board does not have it, and waits until it has drawn its own rows."""
    try:
        board.request(f"open {INSTALLED_APP}")
    except CommandError:
        install_from_store(board)
        # The new package joins the app table on the next rescan, which runs on the UI thread.
        deadline = time.monotonic() + 15.0
        while True:
            try:
                board.request(f"open {INSTALLED_APP}")
                break
            except CommandError:
                # Without it the floors below would be measured with no installed app running.
                assert time.monotonic() < deadline, (f"{INSTALLED_APP} is installed but cannot be opened (its "
                                                     "package was refused: see the board's log)")
                time.sleep(0.5)
    wait_state(board, scene="app", app=INSTALLED_APP, depth=1)
    # The module compiles on hal::compute's task, apart from the workers.
    # An app that fails to load quits, and its screen with it.
    deadline = time.monotonic() + 30.0
    while True:
        try:
            rows = board.request("rows")
        except CommandError:
            raise AssertionError(f"{INSTALLED_APP} quit: {board.state()['wasmError']}")
        # No rows yet, then a "Loading…" row once the compile takes a while
        # (INSTALLED_APP always has rows once it runs).
        if rows.strip() not in ("OK", "OK 正在载入…=", "OK Loading…="):
            break
        assert time.monotonic() < deadline, "the installed app is still loading"
        time.sleep(0.5)
    assert "计数=" in rows or "Count=" in rows, rows


def step_memory(board):
    """After everything above, with the installed app running: memory floors, stacks,
    and no display or touch errors."""
    open_installed_app(board)
    s = stat(board)
    print("    %s running; internal free %d, least ever %d; PSRAM free %d, least ever %d; UI stack left %d, workers %d" % (
        INSTALLED_APP, s["internal_free"], s["internal_min"],
        s["psram_free"], s["psram_min"], s["ui_stack_left"], s["worker_stack_left"]))
    assert s["internal_min"] >= INTERNAL_FLOOR, s
    assert s["psram_free"] >= PSRAM_FLOOR and s["psram_min"] >= PSRAM_FLOOR, s
    assert s["ui_stack_left"] >= 2048 and s["worker_stack_left"] >= 1024, s
    assert s["display_errors"] == 0 and s["touch_errors"] <= 3 + s["touch_polls"] // 100 and s["display_selftest"] == 1, s
    stacks = dict(item.rsplit(":", 1) for item in board.request("tasks").split()[1:])
    low = {name: int(left) for name, left in stacks.items() if int(left) < 400}
    board.request("home")
    assert not low, f"tasks close to the end of their stacks: {low}"


STEPS = [step_boot, step_network, step_sensors, step_home, step_apps, step_control_center, step_dark, step_banner,
         step_ring, step_audio, step_idle, step_memory]


def main():
    names = [a for a in sys.argv[1:] if not a.startswith("--")]
    steps = STEPS + [step_alarm] if "--alarm" in sys.argv else STEPS
    if names:
        steps = [s for s in steps + [step_alarm] if s.__name__[5:] in names]
        steps = list(dict.fromkeys(steps))
    failed = []
    with Board() as board:
        board.wait_ready()
        for step in steps:
            name = step.__name__[5:]
            try:
                step(board)
                print(f"ok    {name}", flush=True)
            except (AssertionError, TimeoutError, RuntimeError) as error:
                failed.append(name)
                print(f"FAIL  {name}: {error}", flush=True)
                # Leave whatever the step was in the middle of.
                for line in ("set appearance 0", "home"):
                    try:
                        board.request(line)
                    except (TimeoutError, RuntimeError):
                        pass
    print(f"{len(steps) - len(failed)} of {len(steps)} steps passed; captures in {os.path.relpath(SHOTS, ROOT)}")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
