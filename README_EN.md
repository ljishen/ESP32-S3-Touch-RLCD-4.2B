<p align="center"><img src="docs/images/logo.png" width="180" alt="Mascot: a little robot whose face is a pixel screen"></p>

# ESP32-S3-Touch-RLCD-4.2B

[中文](README.md)

[![CI](https://github.com/ljishen/ESP32-S3-Touch-RLCD-4.2B/actions/workflows/ci.yml/badge.svg)](https://github.com/ljishen/ESP32-S3-Touch-RLCD-4.2B/actions/workflows/ci.yml)
[![License: MIT](https://img.shields.io/badge/License-MIT-black.svg)](LICENSE)

A 1-bit touch OS written from scratch for the Waveshare ESP32-S3-Touch-RLCD-4.2B: 400 × 300 reflective LCD, ~41,600 lines of C++20, no LVGL, and sandboxed WebAssembly apps.

| | | |
|---|---|---|
| ![StandBy](docs/images/standby.png) | ![Home Screen](docs/images/home.png) | ![Control Center](docs/images/control_center.png) |
| ![Weather](docs/images/weather.png) | ![Timer](docs/images/timer.png) | ![Calendar](docs/images/calendar.png) |
| ![Music](docs/images/music.png) | ![Photos](docs/images/photos.png) | ![Assistant](docs/images/assistant.png) |
| ![Home Climate](docs/images/home_climate.png) | ![Store](docs/images/store.png) | ![2048](docs/images/game_2048.png) |
| ![StandBy Analog](docs/images/standby_analog.png) | ![Settings](docs/images/settings.png) | |

All screenshots are captured from the Linux simulator and match the panel pixel for pixel.

## Why this exists

The panel has two colours and no backlight: no translucency, no shadows, no grey text. Depth has to come from shape, dither and motion, so the whole stack is written from scratch for this hardware:

| Component | Spec |
|---|---|
| Display | 400 × 300 1-bit reflective LCD, 119 ppi, no backlight, capacitive touch |
| SoC & memory | Dual-core ESP32-S3, 8 MB PSRAM, 16 MB flash |
| Controls & audio | BOOT and KEY buttons, speaker, microphones |
| Sensors & storage | Temperature/humidity sensor, RTC, microSD slot, battery |

- **Hand-written stack**: the 1-bit renderer (`gfx`), retained-view UI toolkit (`ui`), system shell (`sys`), services (`svc`) and built-in apps total roughly 41,600 lines of C++20 in `main/` (excluding generated font, icon and photo tables), compiled without exceptions, RTTI or LVGL.
- **Column-diffed refresh**: the panel refreshes 32 times a second while anything moves and stays idle when still. A full 400 × 300 redraw takes a couple of milliseconds; the driver diffs frames and sends only changed columns.
- **1-bit grey and dark mode**: grey comes from 4 × 4 ordered dithering; dark appearance inverts the presented frame, while photos are drawn pre-inverted so subjects stay positive.
- **Typography and icons**: Inter paired with Noto Sans SC (full GB 2312 set), plus Framework7 Icons (MIT).

## What it does

Shell and system features:

- **StandBy**: three horizontal pages for widgets (time, weather, indoor climate), clock faces (digital, analog, world/date with lunar date; swipe vertically) and a full-screen photo.
- **Home**: 4 × 2 icon grid and dock with live Calendar and Clock icons, zoom-from-icon app launches and an All Apps list at the end.
- **Control Center**: pull down from the top-right corner for Wi-Fi, Do Not Disturb, dark appearance, low power, volume, now playing, timer and alarm.
- **Voice assistant**: XiaoZhi integration (`xiaozhi.me`). Long-press KEY, hold the home indicator or say "你好小智" (on-device ESP-SR WakeNet) to float it over any screen; it drives the device via MCP tools to open screens and routes, change settings and list, install or remove Store apps.
- **System**: banners, live activity pill in the status bar, ringing screens, dark appearance, runtime Chinese/English switching (Chinese default), first-boot setup and dual-slot OTA updates with automatic rollback (`Settings > General > Software Update`).

Built-in apps:

- **Clock**: alarms, stopwatch and timer.
- **Calendar**: month grid with Chinese lunar calendar, solar terms and festivals.
- **Weather**: Open-Meteo hourly, 7-day and air quality forecasts, plus optional AMap place search with your own key.
- **Photos**: 8 built-in public-domain artworks plus JPEG and PNG images from `/photos` on the SD card.
- **Music**: MP3 playback from `/music` on the SD card and internet radio (CNR stations, CRI, AsiaFM, BBC World Service).
- **Home**: indoor temperature and humidity with day/week history charts.
- **Calculator / Store / Settings**: calculator, signed third-party App Store and device settings.

## Gestures and buttons

| Action | Result |
|---|---|
| Swipe up from bottom | Home; from Home, StandBy |
| Swipe right from left edge | Back |
| Pull down from top-right | Control Center |
| Hold home indicator | Assistant |
| BOOT button | Home |
| KEY button (side) | Short press: StandBy / wake; long press: assistant |

## Install

1. Download `*_usb.zip` from [Releases](https://github.com/ljishen/ESP32-S3-Touch-RLCD-4.2B/releases) and unpack it.
2. Connect the board over USB.
3. Run in the unpacked directory (adjust the serial port for your OS, e.g. `COMx` on Windows or `/dev/cu.usbmodem*` on macOS):

```sh
python -m esptool --chip esp32s3 -p /dev/ttyACM0 write_flash @flash_args
```

- **OTA updates**: after the initial USB flash, later versions install from `Settings > General > Software Update` over two OTA slots with automatic rollback.
- **microSD card (optional)**: place MP3 files in `/music` and JPEG/PNG images in `/photos`.

## Write your own app

Third-party apps live under `/data/apps` as WebAssembly modules executed by WAMR's fast interpreter. You write C against one header, [sdk/rlcd.h](sdk/rlcd.h), with no libc and no WASI, and compile with containerized `tools/build_wasm.sh` (wasi-sdk):

```c
#include "rlcd.h"

static int taps;

RLCD_EXPORT("rlcd_build") void rlcd_build(int screen) {
    (void)screen;
    char digits[12];
    rlcd_title("Hello");
    rlcd_section("", "");
    rlcd_row(1, "Tap me", rlcd_itoa(taps, digits), RLCD_NONE);
}

RLCD_EXPORT("rlcd_event") void rlcd_event(int screen, int id, int value) {
    (void)screen;
    (void)value;
    if (id == 1) {
        taps++;
        rlcd_reload();
    }
}
```

The built `app.wasm` is 862 bytes. To try it in the simulator, put `app.wasm`, `manifest.json` and a 30 × 30 `icon.pbm` in `DIR/data/apps/<id>/` and start `build/host/sim --storage DIR`.

### API levels and sandbox

- **Level 1**: list screens (title, sections, rows, switches, navigation) matching Settings.
- **Level 2**: adds row icons, async confirm/menu/text-input prompts (`rlcd_answer`), persistent storage, visibility-gated timers, banners, visibility callbacks and assistant routes.
- **Level 3**: opens a full-screen 400 × 300 frame canvas, 1-bit sprites, raw touch coordinates, clock and timezone helpers for games.
- **Examples**: [sdk/examples](sdk/examples) contains `counter` (level 1), `notes` (level 2), plus `dodge` and `2048` (level 3).
- **Sandbox guarantees**: every call runs under an instruction budget (`RLCD_MIN_*` in `sdk/rlcd.h` defines guaranteed floors across releases, including 250,000 instructions per call at level 1 and 100,000 per game frame at level 3). Overrunning the budget, touching memory outside linear memory or breaking a limit stops the app and triggers a shell banner.

### App Store

- The catalog ships as assets on the GitHub release tagged `store`, signed with ECDSA P-256 (`micro-ecc`) against an online key and an offline backup public key embedded in firmware.
- Supports revocation, a power-loss-safe dual-file install index, single-bundle icon downloads, screenshot previews, search and categories.
- `tools/store_publish.py` checks packages against the device's rules, signs the catalog and lays out the files to upload.

## Under the hood

Everything outside [main/platform/esp32](main/platform/esp32) is portable C++20 that builds as a headless Linux simulator matching the panel pixel for pixel.

- **Renderer (`gfx`)**: row-major 1-bit canvas (50-byte stride, MSB leftmost) with primitives, bitmap scaling, ordered dithering and font fallback chains.
- **UI toolkit (`ui`)**: retained `View` tree redrawn in full when dirty so the display driver can diff and flush changed columns, with navigation stacks, momentum scrolling, sheets and an on-screen keyboard.
- **Threads and services (`sys` / `svc`)**: only the UI thread touches view state; thread-safe services run background work and HTTP transfers on workers, bump a version counter and call `hal::wakeUi()`.
- **Debug console**: device serial and simulator stdin share one protocol for screenshots, touch injection and state inspection, wrapped by an identical Python API in `tools/board.py` and `tools/simctl.py`.
- **Verification**: 615 C++ unit test cases (`tests/unit`), 171 simulator UI scenarios (`tests/ui`, 170 test functions and one inline scenario), an on-device end-to-end test (`tests/board/test_board.py`), AddressSanitizer/UBSan builds and GitHub Actions CI.

See [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) for module boundaries and console commands, and [docs/DESIGN.md](docs/DESIGN.md) for pixel metrics and motion curves.

## Build and test

Only Docker is needed on the host. Building, testing and flashing run inside the `espressif/idf:v5.5.3` container (Ubuntu 24.04, g++ 13, Python 3.12, ESP-IDF v5.5.3), matching CI:

```sh
tools/env.sh make -C sim test -j                 # unit tests
tools/env.sh make -C sim test-asan -j            # unit tests with AddressSanitizer + UBSan
tools/env.sh make -C sim test-ui                 # simulator scenario tests (shots in build/host/shots/)
tools/idf.sh build                               # firmware
tools/idf.sh flash                               # flash firmware (preserves NVS settings and Wi-Fi)
tools/env.sh python tests/board/test_board.py    # on-board end-to-end test
```

Generated assets (fonts, icons, built-in photos, collation tables) are committed in-tree; `tools/gen_*.py` regenerate them when needed.

## Releases

`PROJECT_VER` in `CMakeLists.txt` sets the firmware version. Pushing a matching tag (such as `v1.0.0`) triggers CI to build and publish the artifacts packed by `tools/package_release.py`, including `latest.json`, which devices read for OTA updates.

## License and credits

Code is licensed under the [MIT License](LICENSE). Notices for fonts, icons, built-in artworks and third-party components are in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

The interface follows iOS interaction conventions without using any Apple artwork, fonts or marks. This project is not affiliated with Apple, Waveshare or XiaoZhi.
