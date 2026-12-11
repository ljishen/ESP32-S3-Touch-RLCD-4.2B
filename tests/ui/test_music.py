#!/usr/bin/env python3
"""Scenario test of the Music app against the simulator.

    tools/env.sh python3 tests/ui/test_music.py

The card is a temporary directory filled with (empty) MP3 files; the fake player
is steered with the simulator's `media` and `card` commands. Rows are found with
the app's console command `mrow INDEX`, and the player is observed through the
app's `state` fields (prefix music_). Captures go to build/host/shots/music/.
"""
import os
import shutil
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, "tools"))
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from simctl import Sim  # noqa: E402
from test_settings import ALERT_LEFT, ALERT_RIGHT, alert_button_y  # noqa: E402

SHOTS = os.path.join(ROOT, "build", "host", "shots", "music")

# Loose files first, then each album folder: the order the service lists them in.
SONGS = ["01 - 周杰伦 - 晴天.mp3", "02 - 陈奕迅 - 十年.mp3", "03 Moon River.mp3",
         "Daft Punk - Something About Us.mp3",
         "Kind of Blue/01 - Miles Davis - So What.mp3",
         "夜曲/01 - 周杰伦 - 夜曲.mp3", "夜曲/02 - 周杰伦 - 发如雪.mp3"]
TITLES = ["晴天", "十年", "Moon River", "Something About Us", "So What", "夜曲", "发如雪"]
STATION = 2       # a station in the middle of the list
STATIONS = 10

TAB_LIBRARY, TAB_RADIO = (168, 266), (232, 266)
MINI, MINI_PLAY, MINI_NEXT = (150, 218), (328, 218), (366, 218)
# Now Playing.
BACKDROP = (200, 8)
GRABBER = (200, 28)
SCRUB_Y, SCRUB_LEFT, SCRUB_RIGHT = 126, 29, 371  # knob centres at 0 and 1
TRANSPORT_Y = 192
SHUFFLE, PREVIOUS, PLAY, NEXT, REPEAT = [(x, TRANSPORT_Y) for x in (34, 124, 200, 276, 366)]
VOLUME_Y, VOLUME_LEFT, VOLUME_RIGHT = 248, 59, 341
CC_WIFI = (190, 42)
CARD_POLL_MS = 10000


def shot(sim, name):
    return sim.shot(os.path.join(SHOTS, name + ".png"))


def expect(sim, **want):
    state = sim.state()
    for key, value in want.items():
        assert state.get(key) == value, f"{key}: expected {value!r}, got {state.get(key)!r}"
    return state


def between(sim, key, low, high):
    value = sim.state()[key]
    assert low <= value <= high, f"{key}: expected {low}..{high}, got {value}"
    return value


def frames_during(sim, ms):
    """Frames presented in the next `ms`, started just after a minute boundary so
    that the status bar's clock does not add one."""
    sim.advance(60000 - sim.state()["uptime_ms"] % 60000 + 1000)
    sim.perf(reset=True)
    sim.advance(ms)
    return sim.perf()["frames"]


def assert_idle(sim, what):
    frames = frames_during(sim, 5000)
    assert frames == 0, f"{what}: {frames} frames presented while nothing changes"


def row(sim, index):
    reply = sim.request(f"mrow {index}").split()
    return int(reply[2]), int(reply[3])


def tap_row(sim, index):
    sim.tap(*row(sim, index))
    sim.advance(300)


def music_dir(tmp):
    return os.path.join(tmp, "sd", "music")


def fill_card(tmp):
    for name in SONGS:
        path = os.path.join(music_dir(tmp), name)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "wb") as file:
            file.write(b"ID3")


def reopen(sim):
    """Leaves and resumes the app, which looks at the card again."""
    sim.request("home")
    sim.advance(600)
    sim.request("open music")
    sim.advance(600)
    expect(sim, scene="app", app="music")


def relaunch(sim):
    """A cold start: the texts are made in the language current at launch."""
    sim.request("open calculator")
    sim.advance(600)
    sim.request("open music")
    sim.advance(600)


def open_now_playing(sim):
    sim.tap(*MINI)
    sim.advance(500)
    expect(sim, music_sheet=True, overlay="modal")


def close_now_playing(sim):
    sim.swipe(GRABBER[0], GRABBER[1], GRABBER[0], 260, 250)
    sim.advance(600)
    expect(sim, music_sheet=False, overlay="none")


def toggle_wifi(sim):
    sim.request("cc")
    sim.advance(500)
    sim.tap(*CC_WIFI)
    sim.request("cc")
    sim.advance(2500)  # joining takes a moment


def test_empty(sim):
    sim.request("open music")
    sim.advance(600)
    expect(sim, app="music", screen="资料库", music_tab="library", music_empty="nosongs", music_rows=0,
           music_mini=False, music_source="none", music_sheet=False)
    shot(sim, "01_no_songs")
    assert_idle(sim, "empty library")

    sim.request("card out")
    sim.advance(CARD_POLL_MS + 1000)
    expect(sim, music_empty="nocard")
    shot(sim, "02_no_card")
    sim.request("card in")
    sim.advance(CARD_POLL_MS + 1000)
    expect(sim, music_empty="nosongs")


def test_library(sim, tmp):
    fill_card(tmp)
    reopen(sim)
    expect(sim, music_empty="", music_rows=len(SONGS), music_mini=False, screen="资料库")
    shot(sim, "03_library")
    assert_idle(sim, "library")

    # A tap plays the song; the row is marked and the mini player appears.
    sim.request("media duration 200000")
    tap_row(sim, 1)
    expect(sim, music_source="library", music_state="playing", music_index=1, music_title=TITLES[1],
           music_status="陈奕迅", music_dur=200000, music_mini=True, playing=True, pill="music_note")
    sim.advance(2000)
    shot(sim, "04_library_playing")
    assert_idle(sim, "library while a song plays")

    # The queue carries on through the list when a song ends.
    sim.request("media duration 4000")  # shorter than what has been played: it ends now
    sim.advance(1000)
    expect(sim, music_index=2, music_title=TITLES[2], music_state="playing", music_status="")
    sim.advance(4000)
    expect(sim, music_index=3, music_title=TITLES[3], music_status="Daft Punk")
    sim.request("media duration 200000")

    # Album folders are sections; scrolling keeps the dock in place.
    tap_row(sim, 6)
    expect(sim, music_index=6, music_title=TITLES[6], music_state="playing")
    shot(sim, "05_library_albums")
    sim.swipe(200, 150, 200, 60)
    sim.advance(800)
    sim.swipe(200, 80, 200, 170)
    sim.advance(800)
    expect(sim, music_index=6, music_mini=True)  # a scroll is not a tap


def test_mini_player(sim):
    tap_row(sim, 1)
    sim.advance(5000)
    sim.tap(*MINI_PLAY)
    paused = expect(sim, music_state="paused", music_index=1, music_mini=True, playing=False)["music_pos"]
    shot(sim, "06_mini_paused")
    assert_idle(sim, "library while paused")
    assert sim.state()["music_pos"] == paused

    # The paused row carries on from where it was rather than starting over.
    tap_row(sim, 1)
    expect(sim, music_state="playing", music_index=1)
    between(sim, "music_pos", paused, paused + 1000)
    sim.tap(*MINI_PLAY)
    expect(sim, music_state="paused")
    sim.tap(*MINI_PLAY)
    expect(sim, music_state="playing")

    sim.tap(*MINI_NEXT)
    expect(sim, music_index=2, music_title=TITLES[2], music_state="playing", music_sheet=False)

    # Pressing shows; sliding off lets go without opening.
    sim.touch("down", *MINI)
    shot(sim, "07_mini_pressed")
    sim.touch("move", MINI[0], 120)
    sim.touch("up", MINI[0], 120)
    sim.advance(400)
    expect(sim, music_sheet=False)

    # The row that is playing opens Now Playing too.
    tap_row(sim, 2)
    sim.advance(400)
    expect(sim, music_sheet=True, music_index=2)
    between(sim, "music_pos", 1, 5000)
    close_now_playing(sim)


def test_now_playing(sim):
    tap_row(sim, 1)
    sim.advance(6500)
    open_now_playing(sim)
    expect(sim, music_elapsed="0:07", music_title=TITLES[1])
    shot(sim, "08_now_playing")

    # Elapsed time redraws once a second, and only that.
    frames = frames_during(sim, 5000)
    assert frames == 5, f"a playing file draws once a second, not {frames} times in 5 s"
    sim.tap(*PLAY)
    paused = expect(sim, music_state="paused")["music_elapsed"]
    shot(sim, "09_now_paused")
    assert_idle(sim, "Now Playing while paused")
    expect(sim, music_elapsed=paused)
    sim.tap(*PLAY)
    expect(sim, music_state="playing")

    # Previous restarts a song that is under way, and steps back from its start.
    sim.tap(*PREVIOUS)
    expect(sim, music_index=1)
    between(sim, "music_pos", 0, 1000)
    sim.tap(*PREVIOUS)
    expect(sim, music_index=0, music_title=TITLES[0])
    sim.tap(*NEXT)
    sim.tap(*NEXT)
    expect(sim, music_index=2, music_state="playing")

    # A tap on the track seeks there.
    sim.tap(200, SCRUB_Y)
    between(sim, "music_pos", 99000, 101500)
    expect(sim, music_elapsed="1:40")
    # A drag shows where it would land and seeks once, on release.
    sim.settle(False)
    knob = SCRUB_LEFT + (SCRUB_RIGHT - SCRUB_LEFT) // 2
    sim.touch("down", knob, SCRUB_Y)
    sim.touch("move", knob + 40, SCRUB_Y)
    sim.touch("move", knob + 86, SCRUB_Y)
    sim.advance(100)
    held = expect(sim, music_scrubbing=True)
    between(sim, "music_pos", 99000, 103000)
    assert held["music_elapsed"] == "2:30", held["music_elapsed"]
    shot(sim, "10_now_scrubbing")
    sim.touch("up", knob + 86, SCRUB_Y)
    sim.settle(True)
    sim.advance(100)
    expect(sim, music_scrubbing=False)
    between(sim, "music_pos", 150000, 152500)

    # Shuffle and the three repeat modes.
    sim.tap(*SHUFFLE)
    expect(sim, music_shuffle=True, music_index=2)
    sim.tap(*REPEAT)
    expect(sim, music_repeat="all")
    sim.tap(*REPEAT)
    expect(sim, music_repeat="one")
    shot(sim, "11_now_shuffle_repeat_one")
    sim.request("media duration 153000")
    sim.advance(3500)
    expect(sim, music_index=2, music_state="playing")  # repeat one: the same song again
    between(sim, "music_pos", 0, 3000)
    sim.request("media duration 200000")
    sim.tap(*REPEAT)
    expect(sim, music_repeat="off")
    sim.tap(*SHUFFLE)
    expect(sim, music_shuffle=False)

    # Volume: a tap on the track, then a drag of the knob.
    sim.tap(VOLUME_RIGHT, VOLUME_Y)
    expect(sim, music_volume=100)
    assert sim.request("get volume") == "OK 100"
    span = VOLUME_RIGHT - VOLUME_LEFT
    sim.drag(VOLUME_RIGHT, VOLUME_Y, VOLUME_RIGHT - span * 3 // 4, VOLUME_Y)
    between(sim, "music_volume", 24, 30)
    sim.tap(VOLUME_LEFT + span * 6 // 10, VOLUME_Y)
    expect(sim, music_volume=60, music_sheet=True)

    # Dismissed by dragging it down, or by a tap on what shows behind it.
    close_now_playing(sim)
    expect(sim, music_state="playing")
    open_now_playing(sim)
    sim.tap(*BACKDROP)
    sim.advance(600)
    expect(sim, music_sheet=False, music_state="playing")


def test_radio(sim):
    sim.tap(*TAB_RADIO)
    sim.advance(300)
    expect(sim, music_tab="radio", screen="电台", music_rows=STATIONS, music_source="library")
    shot(sim, "12_radio")

    # Buffering: the row spins and the status line says so, until sound arrives.
    sim.request("media loading 3000")
    sim.settle(False)  # a spinner never settles
    sim.tap(*row(sim, STATION))
    sim.advance(600)
    expect(sim, music_source="radio", music_index=STATION, music_state="loading", music_title="音乐之声",
           music_status="正在缓冲…", music_mini=True)
    shot(sim, "13_radio_buffering")
    sim.tap(*MINI)
    sim.advance(700)
    expect(sim, music_sheet=True, music_state="loading")
    shot(sim, "14_now_buffering")
    sim.advance(2500)
    sim.settle(True)
    sim.advance(300)
    expect(sim, music_state="playing", music_status="央广 · 流行音乐", music_dur=0, music_elapsed="")
    shot(sim, "15_now_live")
    assert_idle(sim, "a radio stream playing")
    sim.request("media loading 0")

    # Next and previous step through the stations; pausing a stream leaves it.
    sim.tap(*NEXT)
    expect(sim, music_index=STATION + 1, music_title="文艺之声", music_state="playing")
    sim.tap(*PREVIOUS)
    expect(sim, music_index=STATION, music_state="playing")
    sim.tap(*PLAY)
    expect(sim, music_state="stopped", music_source="radio", music_error="")
    shot(sim, "16_now_radio_stopped")
    sim.tap(*PLAY)
    expect(sim, music_state="playing")

    # The stream fails: the reason shows in the sheet, the mini player and the row.
    sim.request("media fail")
    sim.advance(1000)
    expect(sim, music_state="stopped", music_error="无法播放", music_status="无法播放", music_sheet=True)
    shot(sim, "17_now_stream_failed")
    close_now_playing(sim)
    shot(sim, "18_radio_stream_failed")
    assert_idle(sim, "a failed station")
    # Tapping the row tries again.
    tap_row(sim, STATION)
    expect(sim, music_state="playing", music_error="", music_sheet=False)
    sim.request("media fail")
    sim.advance(1000)
    expect(sim, music_state="stopped", music_error="无法播放")

    # Without Wi-Fi the list says so and a tap explains instead of failing.
    toggle_wifi(sim)
    expect(sim, overlay="none", music_tab="radio")
    row(sim, STATIONS - 1)  # the note is under the last station
    shot(sim, "19_radio_offline")
    tap_row(sim, STATION)
    expect(sim, overlay="modal", music_state="stopped", music_index=STATION)
    shot(sim, "20_radio_offline_alert")
    sim.tap(ALERT_LEFT, alert_button_y(sim))  # Cancel
    sim.advance(500)
    expect(sim, overlay="none", app="music")
    tap_row(sim, STATION)
    sim.tap(ALERT_RIGHT, alert_button_y(sim))  # Settings
    sim.advance(800)
    expect(sim, app="settings", screen="无线局域网")
    toggle_wifi(sim)
    sim.request("open music")
    sim.advance(600)
    sim.tap(*TAB_RADIO)
    sim.advance(300)
    tap_row(sim, STATION)
    expect(sim, music_state="playing", music_index=STATION, overlay="none")


def test_background(sim):
    """Playback belongs to the service: it survives leaving the app, and the app
    picks it up again when it returns."""
    sim.tap(*TAB_LIBRARY)
    sim.advance(300)
    expect(sim, music_tab="library", music_source="radio", music_mini=True)
    tap_row(sim, 0)
    expect(sim, music_source="library", music_index=0, music_state="playing")
    sim.request("home")
    sim.advance(3000)
    expect(sim, scene="home", playing=True, track=0)
    sim.request("open calculator")  # another app: Music itself is gone
    sim.advance(3000)
    expect(sim, app="calculator", playing=True)
    sim.request("open music")
    sim.advance(600)
    expect(sim, app="music", music_tab="library", music_mini=True, music_index=0, music_state="playing")
    between(sim, "music_pos", 6000, 9000)

    # The card is pulled while its song plays: nothing is left to show.
    sim.request("card out")
    sim.advance(CARD_POLL_MS + 1000)
    expect(sim, music_source="none", music_mini=False, music_empty="nocard", music_rows=0, playing=False)
    # A station keeps the dock while the library is empty.
    sim.tap(*TAB_RADIO)
    sim.advance(300)
    tap_row(sim, STATION)
    sim.tap(*TAB_LIBRARY)
    sim.advance(300)
    expect(sim, music_empty="nocard", music_mini=True, music_source="radio", music_state="playing")
    shot(sim, "21_no_card_radio_playing")
    sim.request("card in")
    sim.advance(CARD_POLL_MS + 1000)
    expect(sim, music_empty="", music_rows=len(SONGS))


def test_dark(sim):
    tap_row(sim, 5)
    sim.advance(42000)
    sim.request("set appearance 1")
    sim.advance(300)
    shot(sim, "22_dark_library")
    open_now_playing(sim)
    shot(sim, "23_dark_now_playing")
    close_now_playing(sim)
    sim.request("set appearance 0")
    sim.advance(300)


def test_language_switch(sim):
    """A language change reaches every visible string at once and keeps the tab:
    the screen is the one a cold start in that language shows."""
    sim.tap(*TAB_RADIO)
    sim.advance(300)
    expect(sim, screen="电台", music_tab="radio")
    sim.request("set language en")
    sim.advance(300)
    expect(sim, scene="app", app="music", screen="Radio", music_tab="radio", music_state="playing")
    live = sim.frame()
    relaunch(sim)
    sim.tap(*TAB_RADIO)
    sim.advance(300)
    assert sim.frame() == live, "Music after a language change differs from a cold start in that language"

    # Home's labels follow too, both ways.
    sim.request("home")
    sim.advance(600)
    english = sim.frame()
    sim.request("set language zh")
    sim.advance(300)
    chinese = sim.frame()
    assert chinese != english, "Home did not redraw its labels"
    sim.request("set language en")
    sim.advance(300)
    assert sim.frame() == english
    sim.request("set language zh")
    # Music was not on screen: it starts afresh, in Chinese.
    sim.request("open music")
    sim.advance(600)
    expect(sim, screen="资料库", music_tab="library", music_state="playing")


def test_english(sim):
    sim.request("set language en")
    sim.advance(300)
    expect(sim, screen="Library", music_tab="library", music_state="playing")
    shot(sim, "en_library")
    open_now_playing(sim)
    shot(sim, "en_now_playing")
    close_now_playing(sim)
    sim.tap(*TAB_RADIO)
    sim.advance(300)
    expect(sim, screen="Radio")
    sim.request("media loading 3000")
    sim.settle(False)
    sim.tap(*row(sim, STATIONS - 1))
    sim.advance(600)
    expect(sim, music_status="Buffering…", music_title="BBC World Service")
    shot(sim, "en_radio_buffering")
    sim.advance(3000)
    sim.settle(True)
    sim.request("media loading 0")
    sim.tap(*MINI)
    sim.advance(500)
    expect(sim, music_state="playing", music_status="BBC · world news")
    shot(sim, "en_now_live")
    sim.request("media fail")
    sim.advance(1000)
    expect(sim, music_error="Cannot play")
    close_now_playing(sim)
    shot(sim, "en_radio_failed")
    sim.request("card out")
    sim.advance(CARD_POLL_MS + 1000)
    sim.tap(*TAB_LIBRARY)
    sim.advance(300)
    expect(sim, music_empty="nocard", screen="Library")
    shot(sim, "en_no_card_radio_loaded")
    sim.request("card in")
    sim.request("set language zh")


def main():
    shutil.rmtree(SHOTS, ignore_errors=True)
    tmp = tempfile.mkdtemp(prefix="music-ui-")
    try:
        with Sim(args=["--storage", tmp]) as sim:
            sim.request("set autolock 0")  # the waits here must not end on StandBy
            test_empty(sim)
            test_library(sim, tmp)
            test_mini_player(sim)
            test_now_playing(sim)
            test_radio(sim)
            test_background(sim)
            test_dark(sim)
            test_language_switch(sim)
            test_english(sim)
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    print("music: ok, shots in", SHOTS)


if __name__ == "__main__":
    main()
