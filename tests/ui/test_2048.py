#!/usr/bin/env python3
"""Scenario test of the example game sdk/examples/2048 (API level 3) against the simulator.

    tools/env.sh python3 tests/ui/test_2048.py

Installs the example as built by tools/build_wasm.sh into a --storage directory
of its own, and for some tests writes the game's save first, to start from a
given board. Plays with swipes, undoes, starts a new game, ends one and makes
2048, and draws the heaviest frame there is: sixteen tiles from 128 up
sliding at once. The game logs when a frame would pass the drawing budget,
which the test reads from the simulator's stderr. Captures go to
build/host/shots/2048/; board.png and late.png are the Store's screenshots.
"""
import glob
import json
import os
import shutil
import struct
import sys
import tempfile
import zlib

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, "tools"))
from simctl import DEFAULT_BINARY, Sim  # noqa: E402

SHOTS = os.path.join(ROOT, "build", "host", "shots", "2048")
EXAMPLE = os.path.join(ROOT, "sdk", "examples", "2048")
APP_ID = "example.game2048"

# sdk/examples/2048/2048.c: the cell pitch, the board's first cell and the buttons.
PITCH, CELL0 = 66, (20 + 29, 18 + 29)
NEW_BUTTON, UNDO_BUTTON = (318, 256), (368, 256)
# The system's question, where the captures over.png and win.png show it: the
# alert's right-hand button (Play Again, New Game), the menu's first option (Keep Going).
ALERT_OK = (266, 185)
MENU_FIRST = (200, 180)
BUDGET_LOG = "drawing budget"


def shot(sim, name):
    return sim.shot(os.path.join(SHOTS, name + ".png"))


def expect(sim, **want):
    state = sim.state()
    for key, value in want.items():
        assert state[key] == value, f"{key}: expected {value!r}, got {state[key]!r} in {state}"
    return state


class Game:
    """A storage directory with the game installed, and its save."""

    def __init__(self):
        self.storage = tempfile.mkdtemp(prefix="2048-ui-")
        self.log = os.path.join(self.storage, "stderr.log")
        package = os.path.join(self.storage, "data", "apps", APP_ID)
        os.makedirs(package)
        for name in ("app.wasm", "icon.pbm", "manifest.json"):
            shutil.copy(os.path.join(EXAMPLE, name), package)
        self.saves = os.path.join(self.storage, "data", "appdata", APP_ID)

    def sim(self):
        """The simulator, its stderr (where the app's rlcd_log goes) kept in self.log."""
        wrapper = os.path.join(self.storage, "sim.sh")
        with open(wrapper, "w") as f:
            f.write(f'#!/bin/sh\nexec "{os.environ.get("SIM_BINARY") or DEFAULT_BINARY}" "$@" 2>>"{self.log}"\n')
        os.chmod(wrapper, 0o755)
        sim = Sim(wrapper, args=["--storage", self.storage])
        sim.request("set autolock 0")
        return sim

    def logged(self):
        return open(self.log).read() if os.path.exists(self.log) else ""

    def write(self, cells, score=0, best=0, won=0, undo=None):
        """A save as the game writes it (struct saved), in a file as svc/appdata.cpp
        writes one: "RLSV", sequence, size, then a CRC-32 of those two and the data."""
        data = (b"2048" + bytes(cells) + bytes(undo or [0] * 16)
                + struct.pack("<III", score, 0, best) + bytes([1 if undo else 0, won, 0, 0]))
        head = struct.pack("<II", 1, len(data))
        os.makedirs(self.saves, exist_ok=True)
        with open(os.path.join(self.saves, "save-a"), "wb") as f:
            f.write(b"RLSV" + head + struct.pack("<I", zlib.crc32(data, zlib.crc32(head))) + data)

    def read(self):
        """The newest save: cells, undo cells, score, best, has_undo, won."""
        newest = None
        for path in glob.glob(os.path.join(self.saves, "save-*")):
            with open(path, "rb") as f:
                raw = f.read()
            seq = struct.unpack("<I", raw[4:8])[0]
            if newest is None or seq > newest[0]:
                newest = (seq, raw[16:])
        assert newest, f"no save under {self.saves}"
        d = newest[1]
        assert d[:4] == b"2048" and len(d) == 52, f"save: expected 52 bytes starting 2048, got {d!r}"
        score, _, best = struct.unpack("<III", d[36:48])
        return {"cells": list(d[4:20]), "undo": list(d[20:36]), "score": score, "best": best,
                "has_undo": d[48], "won": d[49]}

    def close(self):
        shutil.rmtree(self.storage, ignore_errors=True)


def open_game(sim):
    sim.request("open " + APP_ID)
    sim.advance(800)
    return expect(sim, scene="app", app=APP_ID, statusBar=False, wasmError="")


def swipe(sim, direction):
    """A swipe in the middle of the board, clear of the system's edges."""
    x, y = 148, 146
    dx, dy = {"left": (-90, 0), "right": (90, 0), "up": (0, -90), "down": (0, 90)}[direction]
    sim.swipe(x - dx // 2, y - dy // 2, x + dx // 2, y + dy // 2, 120)
    sim.advance(400)


def leave(sim):
    """Home, where rlcd_visible(0) saves whatever a frame has not."""
    sim.key("home")
    sim.advance(600)
    expect(sim, scene="home")


def test_new_game(game):
    with game.sim() as sim:
        open_game(sim)
        shot(sim, "new")
        # A still board presents nothing.
        sim.request("perf reset")
        sim.advance(1000)
        frames = json.loads(sim.request("perf").split(" ", 1)[1])["frames"]
        assert frames == 0, f"frames presented in 1 s of a still board: {frames}"
        leave(sim)
    save = game.read()
    tiles = [c for c in save["cells"] if c]
    assert len(tiles) == 2 and all(c in (1, 2) for c in tiles), f"a new game: expected two 2s or 4s, got {save}"
    assert save["score"] == 0 and not save["has_undo"], f"a new game: expected no score and no undo, got {save}"


def test_play_and_undo(game):
    game.write([1, 1, 0, 0,  0, 0, 0, 0,  0, 0, 0, 0,  0, 0, 0, 2], score=0, best=40)
    with game.sim() as sim:
        open_game(sim)
        swipe(sim, "left")
        shot(sim, "merged")
        leave(sim)
    save = game.read()
    assert save["cells"][0] == 2 and save["score"] == 4, f"2 2 to the left: expected a 4 and score 4, got {save}"
    assert save["cells"][12] == 2, f"the 4 in the last row: expected at its left, got {save['cells']}"
    assert sum(1 for c in save["cells"] if c) == 3, f"after a move: expected the two tiles and a new one, got {save}"
    assert save["has_undo"] and save["undo"][:2] == [1, 1], f"expected the board before the move to undo to, {save}"
    assert save["best"] == 40, f"best: expected 40 kept, got {save['best']}"

    # Packed to the left already, with the move before it to undo.
    game.write([2, 0, 0, 0,  0, 0, 0, 0,  0, 0, 0, 0,  2, 0, 0, 0], score=4, best=40,
               undo=[1, 1, 0, 0,  0, 0, 0, 0,  0, 0, 0, 0,  0, 0, 0, 2])
    with game.sim() as sim:
        open_game(sim)
        # A swipe that moves nothing is no move: the undo stays the one before it.
        swipe(sim, "left")
        sim.tap(*UNDO_BUTTON)
        sim.advance(400)
        shot(sim, "undone")
        leave(sim)
    undone = game.read()
    assert undone["cells"] == [1, 1, 0, 0,  0, 0, 0, 0,  0, 0, 0, 0,  0, 0, 0, 2] and undone["score"] == 0, \
        f"undo: expected the board before the move and score 0, got {undone}"
    assert not undone["has_undo"], f"undo: expected one step only, got {undone}"


def test_saved_after_a_pause(game):
    # On the board a save's flash erase holds up the whole UI for tens of ms
    # (sdk/examples/2048/2048.c, rlcd_frame), so the game saves once it is still.
    start = [1, 1, 0, 0,  0, 0, 0, 0,  0, 0, 0, 0,  0, 0, 0, 2]
    game.write(start, score=0, best=40)
    with game.sim() as sim:
        open_game(sim)
        # Past RLCD_FRAME_SAVE_INTERVAL_MS (sdk/rlcd.h, 5 s) of swipes, each
        # well inside IDLE_AFTER_MS (2048.c, 2 s) of the one before.
        for direction in ["left", "up", "right", "down"] * 3:
            swipe(sim, direction)
        played = game.read()
        assert played["cells"] == start and played["score"] == 0, \
            f"a save while the board moves: expected the board written at the start, got {played}"
        sim.advance(2500)
        paused = game.read()
        assert paused["cells"] != start and paused["has_undo"], \
            f"2.5 s still after the moves: expected them saved, got {paused}"
        leave(sim)


def test_saved_in_play_without_a_pause(game):
    # SAVE_AFTER_MS (2048.c, 60 s): a reset loses no more than that.
    start = [1, 1, 0, 0,  0, 0, 0, 0,  0, 0, 0, 0,  0, 0, 0, 2]
    game.write(start, score=0, best=40)
    directions = ["left", "up", "right", "down"]
    with game.sim() as sim:
        open_game(sim)
        for i in range(100):  # swipe() takes 520 ms of the simulator's clock
            swipe(sim, directions[i % 4])
        played = game.read()
        assert played["cells"] == start, f"52 s of play without a pause: expected no save yet, got {played}"
        for i in range(20):
            swipe(sim, directions[i % 4])
        played = game.read()
        assert played["cells"] != start and played["has_undo"], \
            f"62 s of play without a pause: expected the moves saved, got {played}"
        leave(sim)


def test_new_game_asks_first(game):
    game.write([2, 1, 0, 0,  0, 0, 0, 0,  0, 0, 0, 0,  0, 0, 0, 3], score=4, best=4)
    with game.sim() as sim:
        open_game(sim)
        sim.tap(*NEW_BUTTON)
        sim.advance(600)
        expect(sim, overlay="modal")
        shot(sim, "ask_new")
        sim.tap(*ALERT_OK)
        sim.advance(800)
        expect(sim, overlay="none", wasmError="")
        leave(sim)
    save = game.read()
    assert save["score"] == 0 and save["best"] == 4, f"a new game: expected score 0, best 4, got {save}"


def test_game_over(game):
    # No two neighbours match and no cell is empty.
    game.write([1, 2, 1, 2,  2, 1, 2, 1,  1, 2, 1, 2,  2, 1, 2, 3], score=2340, best=9000)
    with game.sim() as sim:
        open_game(sim)
        sim.advance(600)
        expect(sim, overlay="modal")
        shot(sim, "over")
        sim.tap(*ALERT_OK)
        sim.advance(800)
        expect(sim, overlay="none", wasmError="")
        leave(sim)
    save = game.read()
    assert save["score"] == 0 and sum(1 for c in save["cells"] if c) == 2, f"play again: expected a new game, {save}"
    assert save["best"] == 9000, f"best: expected 9000 kept, got {save['best']}"


def test_win_and_keep_going(game):
    game.write([0, 0, 0, 1,  0, 0, 2, 3,  0, 4, 5, 7,  10, 10, 8, 1], score=20500, best=20500)
    with game.sim() as sim:
        open_game(sim)
        swipe(sim, "left")
        sim.advance(600)
        expect(sim, overlay="modal")
        shot(sim, "win")
        sim.tap(*MENU_FIRST)
        sim.advance(800)
        expect(sim, overlay="none", wasmError="")
        shot(sim, "won")
        leave(sim)
    save = game.read()
    assert save["cells"][12] == 11 and save["won"], f"1024 1024 to the left: expected 2048, won, got {save}"
    assert save["score"] == 20500 + 2048, f"score: expected {20500 + 2048}, got {save['score']}"


def test_undo_takes_back_the_win(game):
    game.write([0, 0, 0, 1,  0, 0, 2, 3,  0, 4, 5, 7,  10, 10, 8, 1], score=20500, best=20500)
    with game.sim() as sim:
        open_game(sim)
        # Undo before the question comes (the move's animation, then ASK_AFTER_MS).
        sim.settle(False)
        sim.touch("down", 190, 146)
        sim.advance(31)
        sim.touch("move", 100, 146)
        sim.advance(31)
        sim.touch("up", 100, 146)
        sim.advance(200)
        expect(sim, overlay="none")
        sim.tap(*UNDO_BUTTON)
        sim.settle(True)
        sim.advance(1500)
        expect(sim, overlay="none", wasmError="")
        leave(sim)
    save = game.read()
    # Undo keeps the best score, so it shows the 2048 was made.
    assert save["best"] == 20500 + 2048, f"best: expected the move to 2048 to count, got {save}"
    assert save["cells"][12:14] == [10, 10] and not save["won"], f"undo: expected 1024 1024 and no win, got {save}"
    with game.sim() as sim:
        open_game(sim)
        swipe(sim, "left")
        sim.advance(600)
        expect(sim, overlay="modal")


def test_heaviest_frame(game):
    # Every tile from 128 up, the most drawing a tile takes, and every one slides.
    game.write([11, 11, 12, 12,  13, 13, 14, 14,  7, 7, 8, 8,  9, 9, 10, 10], score=500000, best=500000, won=1)
    with game.sim() as sim:
        open_game(sim)
        sim.settle(False)
        sim.touch("down", 100, 146)
        sim.advance(31)
        sim.touch("move", 200, 146)
        sim.advance(31)
        shot(sim, "sliding")
        sim.touch("up", 200, 146)
        sim.advance(600)
        expect(sim, wasmError="")
        leave(sim)
    assert BUDGET_LOG not in game.logged(), f"a frame reached the drawing budget:\n{game.logged()}"
    save = game.read()
    assert save["cells"][2:4] == [12, 13] and save["cells"][14:16] == [10, 11], \
        f"right: expected each row's two pairs merged at the right, got {save['cells']}"


def test_store_screenshots(game):
    """The Store's two screenshots: a game under way, and a late one."""
    game.write([1, 0, 0, 0,  2, 1, 0, 0,  4, 3, 2, 1,  8, 7, 5, 3], score=1624, best=5212, undo=[1] * 16)
    with game.sim() as sim:
        open_game(sim)
        shot(sim, "board")
    game.write([1, 2, 1, 0,  3, 4, 2, 1,  5, 6, 7, 3,  11, 10, 8, 4], score=21468, best=21468, won=1, undo=[1] * 16)
    with game.sim() as sim:
        open_game(sim)
        shot(sim, "late")
    assert BUDGET_LOG not in game.logged()


def main():
    for old in glob.glob(os.path.join(SHOTS, "*.png")):
        os.remove(old)
    os.makedirs(SHOTS, exist_ok=True)
    tests = [test_new_game, test_play_and_undo, test_saved_after_a_pause, test_saved_in_play_without_a_pause,
             test_new_game_asks_first, test_game_over, test_win_and_keep_going, test_undo_takes_back_the_win,
             test_heaviest_frame, test_store_screenshots]
    for test in tests:
        game = Game()
        try:
            test(game)
            print(f"ok  {test.__name__}")
        finally:
            game.close()
    print(f"{len(tests)} tests passed; captures in {os.path.relpath(SHOTS, ROOT)}")


if __name__ == "__main__":
    main()
