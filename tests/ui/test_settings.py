#!/usr/bin/env python3
"""Scenario test of the Settings app against the simulator.

    tools/env.sh python3 tests/ui/test_settings.py

Rows are found by title with the console command `row TITLE` (which scrolls
the row into view and answers with its centre) and read back with `rows`; the
services are observed through the app's `state` fields (prefix st_) and the
settings store through `get KEY`. Captures of every screen go to
build/host/shots/settings/.
"""
import datetime
import os
import shutil
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, "tools"))
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from devctl import CommandError  # noqa: E402
from simctl import Sim  # noqa: E402
from test_controls import RETURN, Typist  # noqa: E402

SHOTS = os.path.join(ROOT, "build", "host", "shots", "settings")

BACK_BUTTON = (24, 38)
SWITCH_X = 352          # centre of a row's switch
PLACE_SEARCH = (200, 78)    # the Places screen: its search field,
FIRST_RESULT = (200, 205)   # and the first place found
SHEET_DONE = (366, 116)  # "Done" of a picker sheet
WHEEL_Y = 209            # the selected row of a picker sheet's wheels
WHEEL_ROW = 30
ALERT_LEFT, ALERT_RIGHT = 134, 266  # the two buttons of an alert
REBOOT_EXIT_CODE = 75


def shot(sim, name):
    return sim.shot(os.path.join(SHOTS, name + ".png"))


def expect(sim, **want):
    state = sim.state()
    for key, value in want.items():
        assert state[key] == value, f"{key}: expected {value!r}, got {state[key]!r}"
    return state


def get(sim, key):
    return sim.request(f"get {key}").partition(" ")[2]


def row(sim, title):
    reply = sim.request("row " + title).split()
    return int(reply[2]), int(reply[3])


def tap_row(sim, title):
    sim.tap(*row(sim, title))
    sim.advance(400)


def toggle(sim, title):
    _, y = row(sim, title)
    sim.tap(SWITCH_X, y)
    sim.advance(300)


def rows(sim):
    """The rows of the page on screen: title -> value, with [on]/[off]/[x] marks."""
    listing = sim.request("rows").partition(" ")[2]
    return dict(item.split("=", 1) for item in listing.split("|")) if listing else {}


def back(sim):
    sim.tap(*BACK_BUTTON)
    sim.advance(400)


def open_settings(sim, *path):
    """Cold path from the root: opens Settings and taps down `path`."""
    sim.request("home")
    sim.request("open settings")
    sim.advance(600)
    while sim.state()["depth"] > 1:
        back(sim)
    for title in path:
        tap_row(sim, title)


def expect_idle(sim):
    """A screen at rest presents no frames."""
    sim.advance(600)
    sim.perf(reset=True)
    sim.advance(2000)
    frames = sim.perf()["frames"]
    assert frames == 0, f"{sim.state()['screen']}: {frames} frames presented while idle"


def alert_button_y(sim):
    """Centre line of the buttons of the alert on screen: they are the bottom 40
    pixels of the card, whose bottom edge is the lowest row that is ink right
    across the card (but for the divider between two buttons) with clean paper
    just above it; the dimmed scene around the card is neither."""
    frame = sim.frame()
    paper = 1 if sim.state()["dark"] else 0  # dark appearance is the frame inverted
    columns = range(90, 310)

    def ink(y):
        return sum((frame[y * 50 + x // 8] >> (7 - x % 8) & 1) != paper for x in columns)

    for y in range(290, 60, -1):
        if ink(y) >= len(columns) - 2 and ink(y - 3) <= 2:
            return y - 20
    raise AssertionError("no alert on screen")


def tap_alert(sim, x):
    sim.tap(x, alert_button_y(sim))
    sim.advance(400)


def tap_sheet_option(sim, index, count):
    """Option `index` of an action sheet with `count` options (Cancel is below)."""
    sim.tap(200, 220 - 40 * (count - 1 - index))
    sim.advance(400)


def type_and_return(sim, text):
    Typist(sim).type(text)
    sim.tap(*RETURN)


# --- Scenarios ------------------------------------------------------------------------


def test_root(sim):
    open_settings(sim)
    expect(sim, scene="app", app="settings", screen="设置", depth=1)
    shown = rows(sim)
    assert list(shown) == ["无线局域网", "声音", "专注模式", "显示", "语音助手", "天气", "电池", "通用"], shown
    assert shown["无线局域网"] == "Home" and shown["电池"] == "78%" and shown["显示"] == "浅色", shown
    assert shown["天气"] == sim.state()["st_place"] != ""
    shot(sim, "root")
    expect_idle(sim)
    sim.swipe(200, 230, 200, 90)
    sim.advance(800)
    shot(sim, "root_scrolled")  # the large title has collapsed into the bar

    # The deep link Control Center uses, from anywhere in the app.
    tap_row(sim, "通用")
    expect(sim, screen="通用", depth=2)
    sim.request("open settings wifi")
    sim.advance(400)
    expect(sim, screen="无线局域网", depth=2)
    back(sim)
    expect(sim, screen="设置", depth=1)


def test_wifi(sim):
    open_settings(sim, "无线局域网")
    expect(sim, screen="无线局域网", st_wifi="connected", st_ssid="Home", st_known=1)
    shown = rows(sim)
    assert shown == {"无线局域网": "[on]", "Home": "已连接", "Cafe Guest": "", "Office-5G": ""}, shown
    shot(sim, "wifi")
    expect_idle(sim)

    # The network in use.
    tap_row(sim, "Home")
    expect(sim, screen="Home", depth=3)
    shown = rows(sim)
    assert shown["状态"] == "已连接" and shown["IP 地址"] == "192.168.1.100" and shown["信号强度"] == "-48 dBm", shown
    shot(sim, "wifi_network")
    back(sim)

    # An open network joins at once and is remembered.
    sim.settle(False)
    sim.tap(*row(sim, "Cafe Guest"))
    sim.advance(300)
    expect(sim, st_wifi="connecting", st_ssid="Cafe Guest")
    shot(sim, "wifi_joining")
    sim.settle(True)
    sim.advance(1500)
    expect(sim, st_wifi="connected", st_ssid="Cafe Guest", st_known=2, overlay="none")
    shown = rows(sim)
    assert shown["Cafe Guest"] == "已连接" and "Home" in shown, shown
    shot(sim, "wifi_my_networks")

    # A secured one asks for its password; a wrong one is reported and can be retried.
    tap_row(sim, "Office-5G")
    expect(sim, overlay="modal")
    shot(sim, "wifi_password")
    type_and_return(sim, "wrongpass")
    sim.advance(2500)
    expect(sim, overlay="modal", st_known=2)
    assert sim.state()["st_wifi"] != "connected"
    shot(sim, "wifi_wrong_password")
    tap_alert(sim, ALERT_RIGHT)  # Try Again: the password entry returns
    expect(sim, overlay="modal")
    type_and_return(sim, "password1")
    sim.advance(2500)
    expect(sim, st_wifi="connected", st_ssid="Office-5G", st_known=3, overlay="none")

    # A remembered network in range offers to join or to forget.
    tap_row(sim, "Home")
    expect(sim, overlay="modal")
    shot(sim, "wifi_known_options")
    tap_sheet_option(sim, 0, 2)  # Join This Network
    sim.advance(2000)
    expect(sim, st_wifi="connected", st_ssid="Home", overlay="none")

    # Forget a remembered network: action sheet, then a confirmation.
    tap_row(sim, "Cafe Guest")
    tap_sheet_option(sim, 1, 2)
    expect(sim, overlay="modal", st_known=3)
    shot(sim, "wifi_forget_alert")
    tap_alert(sim, ALERT_LEFT)  # Cancel keeps it
    expect(sim, overlay="none", st_known=3)
    tap_row(sim, "Cafe Guest")
    tap_sheet_option(sim, 1, 2)
    tap_alert(sim, ALERT_RIGHT)
    expect(sim, overlay="none", st_known=2)
    assert rows(sim)["Cafe Guest"] == "", "a forgotten network is an unknown one again"

    # Forget the network in use from its own screen: back on the list, disconnected.
    tap_row(sim, "Home")
    expect(sim, screen="Home")
    tap_row(sim, "忽略此网络")
    tap_alert(sim, ALERT_RIGHT)
    sim.advance(600)
    expect(sim, screen="无线局域网", depth=2, st_known=1)
    assert sim.state()["st_ssid"] != "Home"
    sim.advance(8000)  # the remaining known network is joined by itself
    expect(sim, st_wifi="connected", st_ssid="Office-5G")

    # The switch.
    toggle(sim, "无线局域网")
    expect(sim, st_wifi="off")
    assert get(sim, "wifi_on") == "0"
    assert rows(sim) == {"无线局域网": "[off]"}
    shot(sim, "wifi_off")
    expect_idle(sim)
    toggle(sim, "无线局域网")
    sim.advance(4000)
    expect(sim, st_wifi="connected", st_ssid="Office-5G")
    assert get(sim, "wifi_on") == "1"

    # Leave the world as it was found: Home known and joined.
    tap_row(sim, "Home")
    type_and_return(sim, "secret12")
    sim.advance(2500)
    expect(sim, st_wifi="connected", st_ssid="Home", st_known=2)


def test_sounds(sim):
    open_settings(sim, "声音")
    expect(sim, screen="声音", st_volume=60)
    shot(sim, "sounds")
    expect_idle(sim)
    _, y = row(sim, "#0")  # the volume row has no title
    sim.drag(228, y, 330, y)
    sim.advance(600)
    volume = sim.state()["st_volume"]
    assert 90 <= volume <= 100, volume
    assert get(sim, "volume") == str(volume)
    sim.drag(330, y, 100, y)
    sim.advance(600)
    low = sim.state()["st_volume"]
    assert 5 <= low <= 25, low
    shot(sim, "sounds_volume_low")
    sim.request("set volume 60")
    sim.advance(100)

    for title, key in (("触摸音效", "touch_snd"), ("整点报时", "chime")):
        assert get(sim, key) == "0"
        toggle(sim, title)
        assert get(sim, key) == "1" and rows(sim)[title] == "[on]"
    shot(sim, "sounds_switches_on")
    for title, key in (("触摸音效", "touch_snd"), ("整点报时", "chime")):
        toggle(sim, title)
        assert get(sim, key) == "0"


def test_focus(sim):
    open_settings(sim, "专注模式")
    assert rows(sim) == {"勿扰模式": "[off]", "定时开启": "[off]"}
    shot(sim, "focus")
    toggle(sim, "勿扰模式")
    assert get(sim, "dnd") == "1"
    back(sim)
    assert rows(sim)["专注模式"] == "勿扰模式"
    tap_row(sim, "专注模式")
    toggle(sim, "勿扰模式")
    assert get(sim, "dnd") == "0"

    toggle(sim, "定时开启")
    assert get(sim, "dnd_sched") == "1"
    shown = rows(sim)
    assert shown["开始"] == "22:00" and shown["结束"] == "次日 07:00", shown
    shot(sim, "focus_schedule")  # 21:41: not inside the window yet
    expect_idle(sim)

    tap_row(sim, "开始")
    expect(sim, overlay="modal")
    shot(sim, "focus_from_sheet")
    sim.tap(164, WHEEL_Y - WHEEL_ROW)  # the hour above: 21
    sim.advance(600)
    assert get(sim, "dnd_from") == str(21 * 60)
    sim.tap(236, WHEEL_Y + WHEEL_ROW)  # the minute below: 01
    sim.advance(600)
    assert get(sim, "dnd_from") == str(21 * 60 + 1)
    sim.tap(*SHEET_DONE)
    sim.advance(500)
    expect(sim, overlay="none")
    assert rows(sim)["开始"] == "21:01"
    shot(sim, "focus_schedule_active")  # 21:41 is inside 21:01 - 07:00: the footer says so

    tap_row(sim, "结束")
    sim.drag(164, WHEEL_Y, 164, WHEEL_Y - 2 * WHEEL_ROW)  # two hours later: 09
    sim.advance(800)
    assert get(sim, "dnd_to") == str(9 * 60)
    sim.swipe(200, 150, 200, 290)  # dragging the sheet down closes it too
    sim.advance(600)
    expect(sim, overlay="none")
    assert rows(sim)["结束"] == "次日 09:00"

    # 12-hour form follows the clock setting.
    sim.request("set time_24h false")
    sim.advance(200)
    shown = rows(sim)
    assert shown["开始"] == "下午9:01" and shown["结束"] == "次日 上午9:00", shown
    tap_row(sim, "开始")
    shot(sim, "focus_sheet_12h")
    sim.tap(*SHEET_DONE)
    sim.advance(500)
    sim.request("set time_24h true")
    sim.request("set dnd_from 1320")
    sim.request("set dnd_to 420")
    toggle(sim, "定时开启")
    assert get(sim, "dnd_sched") == "0" and "开始" not in rows(sim)


def test_display(sim):
    open_settings(sim, "显示")
    shot(sim, "display")
    expect_idle(sim)
    tap_row(sim, "深色")
    expect(sim, dark=True)
    assert get(sim, "appearance") == "1" and rows(sim)["深色"] == "[x]"
    shot(sim, "display_dark")
    tap_row(sim, "自动")
    assert get(sim, "appearance") == "2"
    expect(sim, dark=True)  # 21:41, after sunset
    tap_row(sim, "浅色")
    expect(sim, dark=False)
    assert get(sim, "appearance") == "0"

    # StandBy: the shell's own position follows.
    tap_row(sim, "页面")
    expect(sim, screen="页面", depth=3, standbyPage=0)
    tap_row(sim, "时钟")
    expect(sim, standbyPage=1)
    assert get(sim, "sb_page") == "1" and rows(sim)["时钟"] == "[x]"
    shot(sim, "display_standby_page")
    back(sim)
    tap_row(sim, "表盘")
    tap_row(sim, "指针")
    expect(sim, standbyFace=1)
    assert get(sim, "sb_face") == "1"
    back(sim)
    tap_row(sim, "照片")
    photos = list(rows(sim))
    assert len(photos) >= 2 and get(sim, "sb_photo") == ""
    tap_row(sim, photos[1])
    assert get(sim, "sb_photo").startswith("builtin:")
    assert rows(sim)[photos[1]] == "[x]"
    shot(sim, "display_standby_photo")
    back(sim)
    shown = rows(sim)
    assert shown["页面"] == "时钟" and shown["表盘"] == "指针" and shown["照片"] == photos[1], shown

    # Auto-lock: the shortest interval, then wait it out.
    tap_row(sim, "自动锁定")
    assert rows(sim) == {"30 秒": "", "1 分钟": "[x]", "2 分钟": "", "5 分钟": "", "永不": ""}
    tap_row(sim, "30 秒")
    assert get(sim, "autolock") == "30"
    shot(sim, "display_auto_lock")
    back(sim)
    assert rows(sim)["自动锁定"] == "30 秒"
    sim.advance(31000)
    expect(sim, scene="standby", standbyPage=1, standbyFace=1)
    shot(sim, "display_standby_result")
    sim.request("set autolock 60")
    sim.request("standby 0 0")
    open_settings(sim, "显示", "照片")
    tap_row(sim, photos[0])
    assert rows(sim)[photos[0]] == "[x]"


def test_assistant(sim):
    open_settings(sim, "语音助手")
    expect(sim, st_assistant="idle")
    assert rows(sim) == {"语音助手": "[on]", "语音唤醒": "[on]", "状态": "已就绪", "解除绑定": ""}
    shot(sim, "assistant")
    expect_idle(sim)
    toggle(sim, "语音唤醒")
    assert get(sim, "asst_wake") == "0"
    toggle(sim, "语音唤醒")
    assert get(sim, "asst_wake") == "1"

    toggle(sim, "语音助手")
    expect(sim, st_assistant="off")
    assert get(sim, "asst_on") == "0" and rows(sim) == {"语音助手": "[off]"}
    shot(sim, "assistant_off")
    back(sim)
    assert rows(sim)["语音助手"] == "关"
    tap_row(sim, "语音助手")
    toggle(sim, "语音助手")
    sim.advance(1500)
    expect(sim, st_assistant="idle")

    # Unbinding asks first. The simulated service binds the device again at once.
    tap_row(sim, "解除绑定")
    expect(sim, overlay="modal")
    shot(sim, "assistant_unbind_alert")
    tap_alert(sim, ALERT_LEFT)
    expect(sim, overlay="none", st_assistant="idle")
    tap_row(sim, "解除绑定")
    tap_alert(sim, ALERT_RIGHT)
    sim.advance(2500)
    expect(sim, overlay="none", st_assistant="idle")


def test_assistant_unbound():
    """A device the service does not know shows its binding code."""
    with Sim(os.environ.get("SIM_BINARY"), args=["--unbound"]) as sim:
        open_settings(sim, "语音助手")
        expect(sim, st_assistant="needs_binding", st_code="135790")
        shown = rows(sim)
        assert shown["状态"] == "等待绑定" and "绑定码" in shown and "解除绑定" not in shown, shown
        shot(sim, "assistant_binding")
        tap_row(sim, "我已完成绑定")  # asks the service again; it still answers with the code
        sim.advance(2000)
        expect(sim, st_assistant="needs_binding", st_code="135790")
        expect_idle(sim)


def test_weather(sim):
    open_settings(sim, "天气")
    located = sim.state()["st_place"]
    expect(sim, st_wx_auto=True)
    assert rows(sim) == {"自动定位": "[on]", "地点": located, "摄氏度 °C": "[x]", "华氏度 °F": "", "高德 Key": "未填写"}
    shot(sim, "weather")
    expect_idle(sim)

    # Leaving automatic without a city opens the Weather app's places; going back keeps automatic.
    toggle(sim, "自动定位")
    sim.advance(400)
    expect(sim, screen="地点", depth=3, st_wx_auto=True)
    back(sim)
    expect(sim, screen="天气", depth=2, st_wx_auto=True)
    assert rows(sim)["自动定位"] == "[on]"

    # Search and choose.
    tap_row(sim, "地点")
    expect(sim, screen="地点", depth=3)
    sim.tap(*PLACE_SEARCH)
    sim.advance(400)
    type_and_return(sim, "shenzhen")
    sim.advance(600)
    expect(sim, overlay="none", wx_search="results")
    shot(sim, "weather_results")
    sim.tap(*FIRST_RESULT)
    sim.advance(500)
    expect(sim, screen="天气", depth=2, st_wx_auto=False, st_place="深圳")
    assert get(sim, "wx_city") == "深圳" and get(sim, "wx_auto") == "0"
    shown = rows(sim)
    assert shown["自动定位"] == "[off]" and shown["地点"] == "深圳", shown
    shot(sim, "weather_manual")

    # Back to automatic, and off again: the chosen city is remembered, nothing is asked.
    toggle(sim, "自动定位")
    sim.advance(600)
    expect(sim, st_wx_auto=True, st_place=located)
    toggle(sim, "自动定位")
    sim.advance(600)
    expect(sim, overlay="none", st_wx_auto=False, st_place="深圳")
    toggle(sim, "自动定位")
    sim.advance(600)

    tap_row(sim, "华氏度 °F")
    assert get(sim, "fahrenheit") == "1" and rows(sim)["华氏度 °F"] == "[x]"
    tap_row(sim, "摄氏度 °C")
    assert get(sim, "fahrenheit") == "0"


def test_battery(sim):
    open_settings(sim, "电池")
    shown = rows(sim)
    assert shown["电量"] == "78%" and shown["状态"] == "未在充电" and shown["电压"] == "3.95 V", shown
    expect(sim, st_low_power=False)
    shot(sim, "battery")
    expect_idle(sim)
    toggle(sim, "低电量模式")
    expect(sim, st_low_power=True)
    assert get(sim, "low_power") == "1"
    shot(sim, "battery_low_power")
    toggle(sim, "低电量模式")
    expect(sim, st_low_power=False)


def test_about(sim):
    open_settings(sim, "通用")
    assert list(rows(sim)) == ["关于本机", "软件更新", "日期与时间", "语言与地区", "存储空间", "还原"]
    shot(sim, "general")
    expect_idle(sim)
    tap_row(sim, "关于本机")
    shown = rows(sim)
    assert shown["软件版本"] == "v1.0.0" and shown["无线局域网"] == "Home", shown
    assert shown["IP 地址"] == "192.168.1.100" and shown["MAC 地址"] == "02:00:00:00:00:01", shown
    assert shown["内部存储"] == "2.0 MB", shown
    shot(sim, "about")
    row(sim, "开源许可")  # scrolls to the end
    shot(sim, "about_end")
    tap_row(sim, "开源许可")
    expect(sim, screen="开源许可", depth=4)
    # The screen lists what THIRD_PARTY_NOTICES.md lists, in its order.
    with open(os.path.join(ROOT, "THIRD_PARTY_NOTICES.md"), encoding="utf-8") as notices:
        components = [line[4:].strip() for line in notices if line.startswith("### ")]
    listed = ["Built-in pictures" if name == "内置图片" else name for name in rows(sim)]
    assert listed == components, f"Licences screen {listed} != notices {components}"
    shot(sim, "licences")
    expect_idle(sim)


def test_update(sim):
    open_settings(sim, "通用", "软件更新")
    # Nothing is published: opening the screen checks, and the check fails.
    expect(sim, st_update="failed")
    assert list(rows(sim)) == ["无法检查更新", "重试"]
    shot(sim, "update_check_failed")
    expect_idle(sim)

    sim.request("release v1.0.0")  # the running version
    tap_row(sim, "重试")
    expect(sim, st_update="uptodate")
    assert list(rows(sim)) == ["已是最新版本", "检查更新"]
    shot(sim, "update_up_to_date")

    sim.request("release v1.1.0")
    tap_row(sim, "检查更新")
    expect(sim, st_update="available")
    shown = rows(sim)
    assert shown["v1.1.0"] == "195 KB" and "下载并安装" in shown, shown
    shot(sim, "update_available")
    back(sim)
    assert rows(sim)["软件更新"] == "v1.1.0"
    back(sim)
    row(sim, "通用")
    assert rows(sim)["通用"] == "有可用更新"
    shot(sim, "root_update_badge")
    tap_row(sim, "通用")
    tap_row(sim, "软件更新")

    tap_row(sim, "下载并安装")
    sim.advance(500)
    expect(sim, st_update="ready")
    assert list(rows(sim)) == ["v1.1.0", "立即重新启动"]
    shot(sim, "update_ready")
    expect_idle(sim)


def test_update_restart():
    """Restart Now boots the installed release: the simulator ends as a reboot."""
    sim = Sim(os.environ.get("SIM_BINARY"))
    try:
        sim.request("release v1.1.0")
        open_settings(sim, "通用", "软件更新")
        expect(sim, st_update="available")
        tap_row(sim, "下载并安装")
        expect(sim, st_update="ready")
        expect_reboot(sim, lambda: tap_row(sim, "立即重新启动"))
    finally:
        sim.close()


def expect_reboot(sim, action):
    try:
        action()
        sim.advance(1000)
    except (CommandError, BrokenPipeError):
        pass
    status = sim.process.wait(timeout=5)
    assert status == REBOOT_EXIT_CODE, f"expected a reboot (exit {REBOOT_EXIT_CODE}), got {status}"


def local(sim):
    """The device's civil time, to the minute."""
    return datetime.datetime.fromisoformat(sim.state()["st_local"])


def test_date_time(sim):
    """Runs last of the scenarios that share a simulator: it leaves the clock changed."""
    minute = datetime.timedelta(minutes=1)
    open_settings(sim, "通用", "日期与时间")
    shown = rows(sim)
    assert shown == {"24 小时制": "[on]", "自动设置": "[on]", "时区": "北京 UTC+8"}, shown
    assert local(sim).date() == datetime.date(2026, 12, 8)
    shot(sim, "date_time")
    expect_idle(sim)

    toggle(sim, "24 小时制")
    assert get(sim, "time_24h") == "0"
    shot(sim, "date_time_12h")  # the status bar follows
    toggle(sim, "24 小时制")
    assert get(sim, "time_24h") == "1"

    # Time zone: the long list opens at the current zone.
    tap_row(sim, "时区")
    expect(sim, screen="时区", depth=4)
    assert rows(sim)["北京"] == "UTC+8[x]"
    shot(sim, "time_zone")
    before = local(sim)
    tap_row(sim, "东京")
    assert get(sim, "time_zone") == "Asia/Tokyo" and rows(sim)["东京"] == "UTC+9[x]"
    assert 60 * minute <= local(sim) - before <= 61 * minute
    back(sim)
    assert rows(sim)["时区"] == "东京 UTC+9"
    sim.request("set time_zone Asia/Shanghai")
    sim.advance(200)

    # Manual date and time.
    toggle(sim, "自动设置")
    assert get(sim, "time_auto") == "0"
    shown = rows(sim)
    now = local(sim)
    assert shown["日期"] == "2026年12月8日" and shown["时间"] in (f"{now:%H:%M}", f"{now - minute:%H:%M}"), shown
    shot(sim, "date_time_manual")
    tap_row(sim, "日期")
    expect(sim, overlay="modal")
    shot(sim, "date_sheet")
    sim.tap(268, WHEEL_Y + WHEEL_ROW)  # the next day
    sim.advance(600)
    assert local(sim).date() == datetime.date(2026, 12, 9)
    sim.tap(208, WHEEL_Y - WHEEL_ROW)  # the month before
    sim.advance(600)
    assert local(sim).date() == datetime.date(2026, 11, 9)
    sim.tap(*SHEET_DONE)
    sim.advance(500)
    expect(sim, overlay="none")
    assert rows(sim)["日期"] == "2026年11月9日"

    tap_row(sim, "时间")
    shot(sim, "time_sheet")
    hour, minute_shown = (int(part) for part in rows(sim)["时间"].split(":"))
    sim.tap(164, WHEEL_Y + WHEEL_ROW)  # the hour below
    sim.advance(600)
    sim.tap(236, WHEEL_Y - WHEEL_ROW)  # the minute above
    sim.advance(600)
    want = datetime.datetime(2026, 11, 9, (hour + 1) % 24, (minute_shown - 1) % 60)
    assert local(sim) == want, (local(sim), want)
    sim.tap(*SHEET_DONE)
    sim.advance(500)
    assert rows(sim)["时间"] == f"{want:%H:%M}"

    # The row follows the clock. (The wait ends on StandBy: auto-lock.)
    sim.advance(61000)
    sim.request("open settings")
    sim.advance(600)
    assert rows(sim)["时间"] == f"{want + minute:%H:%M}"

    toggle(sim, "自动设置")
    assert get(sim, "time_auto") == "1" and "日期" not in rows(sim)


def test_storage(sim):
    open_settings(sim, "通用", "存储空间")
    shown = rows(sim)
    assert shown["音乐"] == "0 首" and shown["照片"] == "0 张", shown
    assert any(title.startswith("已用") for title in shown), shown
    shot(sim, "storage")
    expect_idle(sim)


def test_language(sim):
    """English takes effect at once: every screen of the app is rebuilt in the new
    language and the user stays on the page. The main screens are then captured in
    English."""
    open_settings(sim, "通用", "语言与地区")
    assert rows(sim)["简体中文"] == "[x]"
    shot(sim, "language")
    toggle(sim, "使用华氏度")
    assert get(sim, "fahrenheit") == "1"
    toggle(sim, "使用华氏度")
    tap_row(sim, "English")
    sim.advance(600)
    expect(sim, st_language="en", screen="Language & Region", depth=3)
    assert get(sim, "language") == "en"
    assert rows(sim)["English"] == "[x]" and "Time Zone" in rows(sim)
    back(sim)
    expect(sim, screen="General", depth=2)
    back(sim)
    expect(sim, screen="Settings", depth=1)
    assert list(rows(sim)) == ["Wi-Fi", "Sounds", "Focus", "Display", "Assistant", "Weather", "Battery", "General"]
    shot(sim, "en_root")
    sim.request("set dnd_sched true")
    for title, name in (("Wi-Fi", "wifi"), ("Sounds", "sounds"), ("Focus", "focus"), ("Display", "display"),
                        ("Assistant", "assistant"), ("Weather", "weather"), ("Battery", "battery"),
                        ("General", "general")):
        tap_row(sim, title)
        expect(sim, screen=title, depth=2)
        shot(sim, "en_" + name)
        if title != "General":
            back(sim)
    sim.request("set dnd_sched false")
    sim.request("set time_auto false")
    for title, name in (("About", "about"), ("Software Update", "update"), ("Date & Time", "date_time"),
                        ("Language & Region", "language"), ("Storage", "storage"), ("Reset", "reset")):
        tap_row(sim, title)
        expect(sim, screen=title, depth=3)
        shot(sim, "en_" + name)
        if title == "Date & Time":
            tap_row(sim, "Date")
            shot(sim, "en_date_sheet")
            sim.tap(*SHEET_DONE)
            sim.advance(500)
            sim.request("set time_24h false")
            tap_row(sim, "Time")
            shot(sim, "en_time_sheet_12h")
            sim.tap(*SHEET_DONE)
            sim.advance(500)
            sim.request("set time_24h true")
        if title == "Reset":
            tap_row(sim, "Erase All Content and Settings")
            shot(sim, "en_erase_alert")
            tap_alert(sim, ALERT_LEFT)
        back(sim)
    sim.request("set time_auto true")
    tap_row(sim, "Language & Region")
    tap_row(sim, "简体中文")
    sim.advance(600)
    expect(sim, st_language="zh", screen="语言与地区", depth=3)


def test_reset(sim):
    open_settings(sim, "通用", "还原")
    shot(sim, "reset")
    expect_idle(sim)
    changed = {"volume": "20", "dnd": "1", "appearance": "1", "autolock": "300", "time_24h": "0", "fahrenheit": "1"}
    for key, value in changed.items():
        sim.request(f"set {key} {value}")
    known = sim.state()["st_known"]
    tap_row(sim, "还原所有设置")
    expect(sim, overlay="modal")
    shot(sim, "reset_alert")  # in dark appearance: the setting above is still in force
    tap_alert(sim, ALERT_LEFT)
    expect(sim, overlay="none")
    assert get(sim, "volume") == "20", "Cancel must change nothing"
    tap_row(sim, "还原所有设置")
    tap_alert(sim, ALERT_RIGHT)
    sim.advance(1500)
    defaults = {"volume": "60", "dnd": "0", "appearance": "0", "autolock": "60", "time_24h": "1", "fahrenheit": "0"}
    for key, value in defaults.items():
        assert get(sim, key) == value, f"{key}: {get(sim, key)!r} after the reset"
    # The device stays set up and keeps what the other services store.
    expect(sim, scene="app", app="settings", dark=False, st_volume=60, st_known=known, st_wx_auto=True)
    assert get(sim, "setup_done") == "1"


def test_erase():
    """Erase All Content and Settings wipes the store and restarts."""
    sim = Sim(os.environ.get("SIM_BINARY"))
    try:
        open_settings(sim, "通用", "还原")
        tap_row(sim, "抹掉所有内容和设置")
        expect(sim, overlay="modal")
        shot(sim, "erase_alert")
        tap_alert(sim, ALERT_LEFT)
        expect(sim, overlay="none", scene="app")
        tap_row(sim, "抹掉所有内容和设置")
        y = alert_button_y(sim)
        expect_reboot(sim, lambda: sim.tap(ALERT_RIGHT, y))
    finally:
        sim.close()


def main():
    shutil.rmtree(SHOTS, ignore_errors=True)
    os.makedirs(SHOTS)
    shared = [test_root, test_wifi, test_sounds, test_focus, test_display, test_assistant, test_weather,
              test_battery, test_about, test_update, test_storage, test_language, test_reset, test_date_time]
    alone = [test_assistant_unbound, test_update_restart, test_erase]
    with Sim(os.environ.get("SIM_BINARY")) as sim:  # default: build/host/sim
        for test in shared:
            test(sim)
            print(f"ok   {test.__name__}")
    for test in alone:
        test()
        print(f"ok   {test.__name__}")
    print(f"{len(shared) + len(alone)} scenarios passed; captures in {os.path.relpath(SHOTS, ROOT)}")


if __name__ == "__main__":
    main()
