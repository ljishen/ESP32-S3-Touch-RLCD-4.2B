# Architecture

This document describes the codebase layout, coding conventions, subsystems, WebAssembly app runtime and store, hardware abstraction, debug console, tests, storage partitions, and build environment.

The firmware targets the Waveshare ESP32-S3-Touch-RLCD-4.2B: a 400 × 300, 1-bit reflective LCD with capacitive touch, two buttons, speaker, microphones, temperature/humidity sensor, RTC, microSD, and battery. The system is a small touch OS written from scratch for this panel—its own 1-bit renderer, UI toolkit, system shell, services, and apps, with no LVGL.

Everything except `main/platform/esp32` is portable C++20 and also builds for Linux as a headless simulator, which is how UI work is developed and tested without the board.

## Layout

```
main/
  core/       geometry, time, lunar calendar, UTF-8, JSON, base64, SHA-256, CRC-32, P-256 signatures, HLS playlists, app manifests, localisation, name order
  gfx/        1-bit canvas, shapes, text, images, generated fonts and icons
  ui/         views, controls, scrolling, navigation, sheets, keyboard, animation
  hal/        hal.h (and the headers it includes): the only interface between portable code and a platform
  sys/        UI loop, timers, boot, debug console, app interface (app.h)
    shell/    StandBy, Home, status bar, Control Center, banners, assistant, ringing, setup, gestures
  svc/        services: settings, clock, network, weather, climate, battery, audio, sounds, alarms, assistant (and its MCP tools), update, store, app data, files, photos, notify
  apps/       registry.cpp (the app table) and one directory per app
  wasm/       installed apps: WebAssembly packages under /data/apps, run by WAMR
  platform/
    esp32/    board drivers and ESP-IDF glue (the only code that includes ESP-IDF headers)
    host/     simulator platform (virtual clock, fake devices and network, a directory as storage)
sdk/          rlcd.h (the interface of installed apps, for C) and examples/ (packages built by tools/build_wasm.sh)
sim/          simulator entry point, the fake world it runs in, Makefile
  demo/       toolkit demo and control gallery (sim --demo)
tools/        asset generators, board and simulator drivers, release packaging
assets/       sources for generated assets (fonts, icons and their list, photos)
third_party/  vendored C: stb_image, TJpgDec, WAMR, micro-ecc (see THIRD_PARTY_NOTICES.md)
tests/        unit/ (host C++), ui/ (simulator scenarios), fixtures/ (recorded replies, pictures, wasm modules), board/ (on-device end to end)
docs/
```

### Dependency direction

- **UI stack:** `core ← gfx ← ui ← sys ← apps` (and `wasm`, which sits where `apps` does).
- **Services:** `svc` uses `core`, `hal`, the scheduling calls in `sys/runtime.h` (and no other part of `sys`), and `gfx` in `Photos` (for decoding, scaling, and dithering pictures).
- **Apps:** `apps` use `ui`, `sys`, and `svc` (Settings also opens the Weather app's places screen).
- **Boundaries:** Nothing outside `platform/` may include platform headers. `gfx` and `ui` do not know about services.

## Conventions

- **Language and standard library:** C++20, no exceptions, no RTTI. `std::string`, `std::vector`, `std::function`, and `std::unique_ptr` are fine.
- **Namespaces:** Match directories: `core`, `gfx`, `ui`, `hal`, `sys`, `svc`, `app`, `wasm`.
- **Naming:** Files are `snake_case.h/.cpp`, types are `PascalCase`, functions and variables are `camelCase`, and constants are `kPascalCase`.
- **Comments and cleanup:** Comments say why, not what. No commented-out code, no dead options.
- **Localisation:** User-visible text is written inline as `L("中文", "English")` (`core/l10n.h`), which selects by the language setting. Chinese is the default.
- **Threading:** All UI state is touched only on the UI thread. Services are thread-safe and never call into `ui` or `apps`, nor into `sys` beyond `sys/runtime.h` (see Dependency direction); they bump a version counter and call `hal::wakeUi()`.
- **Time:** Times are UTC epoch seconds (`int64_t`) internally; the RTC stores UTC, and local time comes from the timezone setting.

## Graphics (`gfx`)

### Canvas and tones

`Canvas` is a row-major 1-bit buffer where MSB is the leftmost pixel, bit 1 is ink (black), and bit 0 is paper (white). The screen canvas is 400 × 300 with a 50-byte stride. Dark appearance is a global XOR applied when the frame is presented, so drawing code always draws ink on paper.

`Paint` selects how pixels are written: `Paper`, `Ink`, `Invert`, or a 4 × 4 ordered-dither tone `Paint::tone(n)` (where n = 0..16 ink sixteenths, anchored to device coordinates). `addInk(n)` and `addPaper(n)` write only the ink or only the paper pixels of that tone and leave the others untouched, which is how a screen is dimmed. Tones stand in for grey: `tone(8)` for hairlines and dimming, lighter tones for tracks.

### State and primitives

Canvas state holds an origin and a clip rectangle managed with `save()` / `restore()`. Supported primitives are rects, rounded rects, circles, rings and arcs with thickness and round caps, thick lines with float endpoints (for clock hands), triangles/polygons, squircle (app icon mask), bitmap blits (masked, opaque, scaled), canvas-to-canvas blit, and scaled blit. Shapes are rasterised by sampling at pixel centres so curves are symmetric and stable.

### Text and icons

`Font` is a fallback chain of bitmap faces (Latin face first, then CJK) sharing a baseline. Faces are generated by `tools/gen_fonts.py` into `main/gfx/assets/`.

Text styles (`gfx/typography.h`):

| Style | Use | Latin | CJK |
|---|---|---|---|
| `caption` | status bar, badges | Inter Medium 12 | Noto Sans SC 12 |
| `footnote` | secondary text | Inter Regular 14 | Noto Sans SC Regular 14 |
| `body` | rows, paragraphs | Inter Regular 16 | Noto Sans SC Regular 16 |
| `headline` | nav titles, buttons, emphasis | Inter Bold 16 | Noto Sans SC Bold 16 |
| `title` | card titles | Inter Display Bold 20 | Noto Sans SC Bold 20 |
| `largeTitle` | screen titles | Inter Display Bold 26 | Noto Sans SC Bold 26 |
| `numeral34/48/72/96/120` | temperatures, timers, clock | Inter Display, digits and a few symbols | none |

`body`, `footnote`, `headline`, and `title` carry the full GB 2312 set so any city, song, or reply can be drawn. `caption` and `largeTitle` carry only the characters used in the sources (the generator scans `L(...)` literals) and take any other character from a third face in their chain—`footnote`'s and `title`'s CJK face—drawn on their own baseline. A character outside GB 2312 is drawn as a hollow square of its own width.

Icons are 1-bit bitmaps rasterised from Framework7 Icons (MIT) by `tools/gen_icons.py`, listed in `assets/icons.txt` as `name size`.

## UI toolkit (`ui`)

The UI is a retained tree of `View`s redrawn in full whenever anything is invalid. Because a full redraw of 400 × 300 costs a couple of milliseconds, there is no per-view dirty tracking; the display driver diffs frames and sends only the changed columns.

- **Views (`View`):** Each view has a frame in parent coordinates, children, `draw(Canvas&)` with the origin at the view's top-left, `hitTest`, `touch(const TouchEvent&)`, and `invalidate()`.
- **Touch routing:** The view under the finger on touch-down tracks the gesture. A `ScrollView` ancestor steals the gesture (the tracking view receives `Cancel`) once movement passes the 8 px slop along its axis. Taps highlight on down and fire on up inside.
- **Screens and navigation:** `Screen` is a full-screen view with `onAppear`, `onDisappear`, and `tick(nowMs)`; it carries the navigation bar configuration (title, large title, right bar items) and draws under the status bar when `navBarHidden` is set. `NavStack` handles push/pop with slide transitions and interactive left-edge swipe back.
- **Modals:** `ModalHost` stacks `Sheet` (slides up, grabber, drag down to dismiss, never reaches into the status bar), `Alert`, `ActionSheet`, and full-screen text entry over a dimmed backdrop. `ui::drawDim` is the single dim helper; in dark appearance it removes ink so that it still darkens.
- **Controls:** `Label`, `Button` (filled, outlined, plain, circular icon), `Switch`, `Slider`, `SegmentedControl`, `PageDots`, `ProgressBar`, `StopRing`, `Spinner`, `ScrollView` (momentum, rubber band, scroll indicator, paging), `ListView` (inset grouped sections, optionally under a header view; rows with icon, title, detail, value, chevron, switch, checkmark), `WheelPicker`, `TimePicker`, `DurationPicker`, `Keyboard` + `TextField`, `SearchField` (a button styled like a field that raises full-screen text entry), `TabBar` (floating capsule) and `TabScreen`, `EmptyState`, `LineChart`, and `BarRange`.
- **Animation and metrics:** `ui::Animated` values tween, spring, or decay, registered with the animator while moving; time comes from `hal::millis()`. Standard motion lives in `ui/motion.h`. Metrics and layout constants live in `ui/metrics.h` (see `DESIGN.md`).

## System (`sys`)

### UI loop

The UI loop runs on a single thread:

1. Read touch samples and button events, run system gesture recognition, and deliver events.
2. Run posted closures and timers (`sys::post`, `sys::after`, `sys::every`).
3. Step animations and call `tick()` on visible screens (which compare service version counters and invalidate when changed).
4. If invalid, draw the scene and call `hal::display::present`.
5. While animating or touched, run once per panel refresh (32 Hz); otherwise block until the next timer, touch, button, or `hal::wakeUi()`.

### Shell and gestures

The `Shell` owns the scene layers:

- **StandBy:** The resting face with widgets, clock faces, and photo pages. The shell returns here after the auto-lock interval.
- **Home:** The icon grid and dock.
- **App:** One foreground app. Going Home suspends it so reopening resumes where it was; launching another app replaces it.
- **Overlays:** Drawn above the scene: status bar, home indicator, live activity pill, banners, Control Center, assistant, ringing alarm/timer, and alerts.

System gestures are recognised before views see a touch:
- Swipe up from the bottom edge goes Home (or to StandBy from Home).
- Swipe down from the top-right opens Control Center.
- Swipe right from the left edge goes Back.
- Long-press the home indicator starts the assistant.

Buttons: BOOT is Home; KEY is the side button (short press: StandBy / wake; long press: assistant).

### Apps and language switching

Apps are registered in `apps/registry.cpp` with an id, localized name, icon, and factory for the root `Screen`. An app may also provide a live icon (Calendar date, Clock hands), deep links (`openRoute`, with every route it handles in `routes`, which the shell exposes to the assistant as `self.screen.open`; the Store's pages are named by catalog ids, so it lists none and `self.store.show` opens them), and the route to its current state (`route`).

Because screens hold their strings, changing the language makes the shell rebuild the active app and reopen its current route; suspended apps are closed so they start afresh. Installed apps are kept instead, with their state and screens (`AppInfo::followsLanguage`): each screen describes itself again in the new language.

### Background work

- `sys::async(work, done)` runs `work` on a worker thread and `done` on the UI thread. On the simulator both run inline, keeping tests deterministic.
- `sys::transfer(work, done)` works the same way for HTTP transfers: since `hal::http` handles one request at a time, transfers wait in their own queue and share one worker instead of occupying one each.
- `sys::compute(work, done)` is `sys::async` with `work` on `hal::compute`'s task, for memory-only work that must not wait behind the workers.

## Services (`svc`)

Each service is a singleton with `begin()`, mutex-protected state, `snapshot()` returning a copy, and `version()`. State changes bump the version and wake the UI.

| Service | Responsibility |
|---|---|
| `Settings` | typed key/value over `hal::kv`, defaults, change notification |
| `Clock` | time, timezone, 12/24 h, RTC sync, SNTP |
| `Network` | Wi-Fi scan, join, known networks, connection state |
| `Weather` | Open-Meteo forecast, air quality, geocoding, IP location; AMap place search with the user's key |
| `Climate` | indoor temperature and humidity, 7-day history on `/data` |
| `Battery` | level, charging, on external power or not, low power mode |
| `Audio` | volume, system sounds, media playback (files and radio); the songs in `/sd/music`, at most `kMaxTracks` |
| `Alarms` | alarms with repeat days and snooze, timer, stopwatch |
| `Assistant` | XiaoZhi voice assistant: activation, WebSocket session, MCP tools; the wake word, which on battery is heard only past StandBy, as listening keeps the chip out of light sleep |
| `Update` | manifest check, download, verify, apply, rollback confirmation |
| `Store` | signed app catalog, install, update and removal of apps (see Installed apps) |
| `AppData` | what installed apps save, two files per app on `/data` |
| `Photos` | built-in pictures and the JPEG and PNG files in `/sd/photos`, decode and dither |
| `Notify` | banners and live activities posted by other services |

## Installed apps (`wasm`)

### Package layout and app table

Third-party apps live in one directory per app under `/data/apps`, named by app id (or `<id>.<gen>` when installed by the store). Each package contains `manifest.json` (id, app version, lowest API level needed, localized names by language tag, `routes` for the assistant from level 2, and reserved `permissions`), `app.wasm`, and a 30 × 30 `icon.pbm` (`wasm/package.h`).

- **ID rules:** An installed app's id must contain a dot (`owner.app`) and its last part must not be digits only (rules in `core/app_manifest.h`, shared with services). Built-in app ids have no dot, so a firmware update that adds a built-in app never collides with an installed one; both the package check and the app table refuse an installed id without a dot.
- **Boot and rescan:** Before boot, `wasm::installApps()` reads `/data/apps` and `sys::setInstalledApps` appends them to the app table after built-in apps. After packages are added, updated, or removed, `wasm::rescanApps()` (console `rescan`) reads them on a worker and rebuilds the table on the UI thread. Any unreadable package is skipped with a line on stderr.
- **Running apps during a rescan:** The shell locates any open or suspended app by id—quitting it if gone, while an updated app keeps running on its old package until it closes and frees it.
- **Assistant tool refresh:** Home reloads and the assistant's screen tool is rebuilt for the next `tools/list`. It lists every built-in app and the first `kMaxAssistantInstalled` installed apps in Home's order, with at most `kMaxAssistantInstalledRoutes` of their routes (`sys/shell/rules.h`), and notes how many additional apps open only from Home. The XiaoZhi service requests `tools/list` once per connection right after `initialize`, and the device connects per conversation, so the next conversation sees new apps. The device does not send `notifications/tools/list_changed`: tested on the board mid-conversation (2026-12-13), it produced no second `tools/list` in the 14 to 18 s before the conversation ended, and the open-source xiaozhi-esp32-server only logs device messages.
- **Home layout and All Apps:** Home displays grid apps on 4 × 2 pages above a fixed dock using `/data/home.json` (`sys/shell/home_layout.h`). New apps append after the last icon, removed apps close up their page, dragging moves icons (`HomeLayout::move`), apps in `svc::store::installed()` show a badge that removes them via `svc::store::remove`, and `/data/home.json` is rewritten on a worker when changed. After the grid pages, All Apps lists every app by name (`core/collation.h`; GB 2312 lists its level-1 hanzi by pinyin, generated by `tools/gen_collation.py`).

### Runtime and list apps (API levels 1 and 2)

Modules run in WAMR's fast interpreter (`third_party/wamr`, copied by `tools/vendor_wamr.sh`, built with identical options in firmware and simulator via `wasm/wamr_config.h`), with no WASI and no libc. Apps reach the system solely through imports defined in `wasm/runtime.h`:

- **API level 1:** List screens (title, sections, rows with chevron, switch, or checkmark), push, pop, and redraw.
- **API level 2:** Rows with an icon and second line, questions (confirmation, menu, text input) answered via callback, saved data, a timer active only while on display, banners, and appear/disappear callbacks (`wasm/runtime.h` lists the rules).

`wasm/screen.cpp` turns each described screen into a `ui::ListScreen` so installed apps match Settings in look and feel.

- **Loading and isolation:** Launching reads `app.wasm` on a worker (`wasm/screen.cpp` explains why) and displays the app's name—adding a "Loading…" row after `kLoadingRowDelayMs`—while the module compiles on a task of its own (`sys::compute`), so it never waits behind the workers; that task's stack is in PSRAM, so the compile must not touch the flash. Instantiation and every call into the app run on the UI thread under an instruction budget. Start functions (running code during instantiation) are refused so every call has a budget. An app that exceeds its budget, accesses memory outside its own, breaks a limit, or imports a missing symbol is stopped and quit by the shell (`sys::quitApp`) with a banner.
- **Memory and limits:** One PSRAM pool allocated at boot holds modules, instances, and runtime structures; linear memory is mapped separately up to `kMaxMemoryPages`. Limits (module size, memory, instruction budget per call) live in `wasm/runtime.h` alongside their measured baselines. Fourteen limits have floors in `sdk/rlcd.h` (`RLCD_MIN_*`) that an app may count on and no later firmware goes below; the others have no floor yet. The fourteen are instructions per call, memory pages, rows, sections, text bytes; from level 2, saved bytes, saves and loads per call, and menu options; and from level 3, instructions, drawing calls, and drawing time per frame, sprites and their size, and time zone lookups per call. `wasm/runtime.h` includes `sdk/rlcd.h` and checks each limit against its floor at compile time.

### Canvas apps and games (API level 3)

API level 3 adds full-screen canvas rendering for games and apps that display the date or time:

- **Canvas lifecycle:** A screen whose `rlcd_build` calls `canvas` becomes a full 400 × 300 canvas instead of a list (`wasm/screen.cpp`). `sys::setStatusBarHidden` hides the status bar while in front; the home indicator stays and edge gestures still work. A module that imports `canvas` must export `rlcd_frame`, or instantiation refuses it.
- **Frame scheduling and budget:** While displayed, a `sys::after` timer rescheduled after each frame invokes `rlcd_frame(screen, ms)` every UI beat (`sys::kFrameMs`), or every 1 to `kMaxFrameBeats` beats as set by `frame_every`. The first frame is also scheduled via timer, and none comes while the stack moves, since a frame may push or pop: inside `onAppear` that would come before `ui::NavStack` starts its own transition, and in a back swipe it would end the swipe. Each frame gets `kFrameBudget` (about 17 ms at the rate measured for `kCallBudget`). Requesting `reload` from a frame or touch runs `rlcd_build` in the next frame's slot on the same budget, adding no extra budget to that beat.
- **Drawing and sprites:** Apps have no framebuffer in app memory. Each drawing call (fill, frame, line, disc, ring, text in paper or ink) is stored as a `DrawOp`, capped at `kMaxDrawCalls` and `kFrameDrawBudgetNs` per frame as counted by `RLCD_DRAW_NS_*` in `sdk/rlcd.h` from the canvas rows covered (measured on the board: without this cap, a frame of 512 full-screen lines took 505 ms to draw). After the call returns, the canvas view clears to paper and draws the ops with `gfx::Canvas` on the next paint; coordinates are clipped 4096 past the screen in 64 bits so visible geometry is preserved. A 1-bit sprite up to `kMaxSpriteSize` square is set by id (`sprite_set`, in any call) and drawn by id in a frame; all `kMaxSprites` slots are allocated once in PSRAM on first use, and each `sprite_set` assigns a new version carried in `DrawOp` so redrawn sprites trigger presentation. Identical frames present nothing; differing frames keep the panel in Active mode (`sys::keepActive`). Any UI loop pass taking a full beat ends with a tick's sleep so the idle task can feed the task watchdog. `rlcd_save` from a frame, touch, or rebuild saves at most once every `kFrameSaveIntervalMs`.
- **Touch, system info, and exit guard:** Touches reach `rlcd_touch(screen, phase, x, y)` in canvas coordinates—either whole-gesture or not at all, decided at Down just like frames (only while showing and the stack is still). A lost touch receives Cancel before the next frame or touch, and only the last Move between two frames is delivered because a UI loop pass can read up to 32 samples and each call consumes a frame budget. `rlcd_sys_v3` provides `millis`, `random` (`hal::sys::random`), `time` (UTC, 0 until set), and `utc_offset` (the Settings zone at a given time), which non-canvas apps may also import; `rlcd_local_date` in `sdk/rlcd.h` converts them to a local date. A canvas created with `RLCD_CANVAS_GUARD_EXIT` calls `sys::setExitGuard` while visible: the shell's `canBegin` turns down the first home or back pull and displays the exit hint for `sys::kExitHintMs`, letting a second pull from the same edge through (a pull from the other edge shows that edge's hint).

### SDK and examples

Apps are written in C against `sdk/rlcd.h` and built by `tools/build_wasm.sh` using wasi-sdk in its own container. Examples: `sdk/examples/counter` (level 1), `sdk/examples/notes` (level 2), `sdk/examples/dodge` and `sdk/examples/2048` (level 3). `tests/fixtures/wasm/src` holds test modules that each violate one rule. Built modules are committed so normal builds need no wasm compiler.

### App Store (`svc/store.h` and `apps/store`)

- **Catalog and signatures:** The store (`svc/store.h`) fetches its catalog from assets on the GitHub release tagged `store`. `catalog.json` lists each app with the size and SHA-256 of its three files, plus optional fields: subtitle, category from `kCategories` (unknown categories are treated as none), and under `extras` a `details.json` with description, what's new, and the size and SHA-256 of up to three screenshots, which older firmware skips (`svc/store_catalog.h` explains why they are never placed in `files` and why screenshots live in `details.json` rather than the catalog). The catalog holds at most `kMaxCatalogApps` apps in `kMaxCatalogBytes`—the 64 KB every firmware in the field accepts (`svc/store_catalog.h` explains why neither limit can change). `catalog.sig` is an ECDSA P-256 signature over the exact bytes of `catalog.json` (`third_party/micro-ecc`), checked against two public keys built into the firmware (`svc/store_catalog.h`): an online key and an offline backup key.
- **Publishing and revocation:** `tools/store_publish.py` validates packages against device rules (including `store.json` texts and screenshots against limits read from the headers; a screenshot may be a PNG written by `shot` and is published as PBM), signs the catalog, and outputs `build/store/*` for `gh release upload store build/store/* --clobber`. Private keys stay in `~/.config/rlcd-store` on the publisher's machine. A catalog's serial (signing timestamp) must not be below the newest serial accepted so an old catalog cannot restore a revoked version; devices automatically uninstall revoked versions. The catalog refreshes when Store opens without one or with one at least `kShownForMs` old, and daily once a catalog is stored or an app is installed, so a revocation arrives by itself.
- **Installs, atomic index, and app data:** Installs download and verify every file, write the package to `/data/apps/<id>.<gen>`, and commit the index by alternating between `/data/store-a` and `/data/store-b` (recording installed generations, newest serial, next generation, sequence number, and CRC-32; power loss mid-write leaves the other file intact, and if both files exist and neither reads, nothing is written until one does). Replaced, removed, or incomplete generations are deleted at the next boot before scanning apps (or sooner if space runs low). Transfers use `sys::transfer` under `svc/update.cpp` rules (stalled connections resume with a Range request, retry pauses double up to `kMaxPauseMs`, and transfers fail after `kGiveUpMs` without a new byte or when cancelled). App saved data lives in `/data/appdata/<id>` (`svc/appdata.h`: two alternating files with sequence number and CRC-32 written on a worker; saves exceeding `/data` space are refused immediately). Removal deletes saved data first and drops pending unwritten saves so power loss leaves an app to remove again rather than orphaned data; catalog refreshes delete saved data for apps neither installed nor listed. Developer directories at `/data/apps/<id>` are left alone, with the store generation shown while both exist. Any change triggers `wasm::rescanApps`.
- **Store UI and asset fetches (`apps/store`):** The Store app draws from `svc::store::snapshot()` and redraws when `svc::store::version()` changes. The list fetches all icons together when the catalog includes `icons.bin` (`icon.pbm` files concatenated in catalog order, generated by `tools/store_publish.py`) via `svc::store::fetchIcons`, verifying the bundle and each slice against the catalog's size and SHA-256; otherwise, on failure, or for missing icons, it fetches visible rows one by one via `svc::store::fetchIcon` (checked against the catalog's `icon.pbm` size and SHA-256 so catalog format and signature remain unchanged). Icon fetches run only while no operation is running, retry failed icons on the next appear or Check Again, and discard an `icons.bin` that arrives after a catalog change. `apps/store/store_icons.h` keeps icons in one PSRAM block (its comment explains why) so list rebuilds during downloads copy nothing. An app page fetches `details.json` via `svc::store::fetchDetails` when opened (kept in one PSRAM block inside `svc::store::Details` and freed on close). Its Preview row opens a full-screen horizontal paging `ui::ScrollView` with `ui::PageDots` that fetches screenshots via `svc::store::fetchScreenshot` while shown—visible page first, about 15 KB per PSRAM block, freed on close. Pages and previews share one in-flight fetch slot (separate from icons) so repeated opens on a stalled link do not queue extra requests, and none of the list, page, or preview fetch while Software Update downloads: transfers run one after the other, and the fetch would come minutes later, for a page long closed. The page header (`apps/store/app_header.h`) and list search/category controls attach via `ui::ListView::setHeader`. Installed apps missing from the catalog display their package's glyph from the app table, and the list rebuilds in `tick()` when `sys::appsVersion()` changes. The assistant accesses the store via `self.store.list`, `self.store.show`, `self.store.install`, and `self.store.remove` (`svc/mcp.cpp`); operations continue after replying, and `Snapshot::lastId` identifies which app failed.

### Why installed apps stay on `/data`

Installed apps keep code, icon, assets, and saved data on `/data`. The microSD card is not used to install or run them:

- **Speed:** Only D0 is wired, making the bus 1 bit wide, and the S3's SD host cannot DMA into PSRAM, so reads into a PSRAM buffer go 512 bytes at a time through a bounce buffer.
- **Reliability and integrity:** There is no card-detect line (a removed card is detected only by polling status), and a card edited on another computer could modify verified code.
- **Small footprint:** Modules are at most `kMaxModuleBytes` and 1-bit assets are tiny (a 128 × 128 sprite is 2 KB), so `/data` holds many apps.

At most, the card may carry a package to install, which is copied into `/data` and verified there.

## HAL (`hal/hal.h`)

Free functions grouped by namespace, implemented once per platform:

- **Timing and execution:** `hal::millis`, `hal::wakeUi`, `hal::worker`, `hal::compute`, `hal::sleep`
- **Display and input:** `hal::display` (present, idle/active refresh mode), `hal::touch`, `hal::buttons`
- **Sensors and power:** `hal::rtc`, `hal::climate`, `hal::battery`
- **Storage:** `hal::kv`, `hal::fs` (`/data` internal, `/sd` card)
- **Networking and audio:** `hal::wifi`, `hal::http` (request with streaming body), `hal::ws` (WebSocket client), `hal::sntp`, `hal::audio` (48 kHz output mixer, system sounds, media decode, microphone, Opus, wake word)
- **System and updates:** `hal::ota`, `hal::sys` (reboot, heap, large buffers in PSRAM, MAC, random, app version)

The ESP32 platform keeps the framebuffer in the panel's native layout (column pairs, four rows per byte, bottom-up) and converts only the columns that changed; the panel accepts partial writes as full-height column strips.

## Debug console

A line protocol on USB Serial/JTAG, and on the simulator's stdin, implemented once in `sys/console.cpp`:

```
ping                      PONG <version>
shot                      SHOT 400 300 <crc32>, base64 rows, END
tap X Y | hold X Y MS | swipe X0 Y0 X1 Y1 [MS] | drag X0 Y0 X1 Y1 [MS] | touch down|move|up X Y
key home|side [long]
state                     STATE {json}: scene, app, screen, depth, overlay, dark, animating, heap, wasmError (simulator: why the last installed app stopped), and the fields apps add
perf [reset]              PERF {json}: frames presented, draw and flush timings
open APP-ID [ROUTE] | home | standby [PAGE [FACE]] | cc | assistant
set KEY VALUE | get KEY   settings by key
inject banner [critical] [icon=NAME] TITLE|MESSAGE | ring alarm|timer | timer SECONDS | alarm MINUTES | radio
row TITLE|#INDEX | rows    where a row of the list on the app's top screen is (a tab's list in Music), for scripts that tap rows
rescan                    reads /data/apps again on a worker after packages were added, updated or removed; OK once started,
                          done when `state` shows appsScanning false (appsScanError says why the table was left as it was);
                          appsPackages counts the packages held by the table or a running app,
                          appsPackagesMade those read into new ones since boot (boot's read included; a rescan adds only what changed)
store refresh | install ID | remove ID | cancel
                          the store without the Store app; OK once started, done when `state` shows storePhase idle, then
                          storeFailure (none when it worked), storeSerial (the catalog's, 0 before one) and storeInstalled (id@version ...)
```

The simulator (`sim/main.cpp`, `sim/world.cpp`) adds commands for the fake world:

```
advance MS | settle on|off | time EPOCH | quit
shot FILE.png | record DIR MS
voice wake | hello | heard TEXT | say TEXT | stop | end   the wake word; the assistant's server
media duration MS | loading MS | fail [TEXT]          the fake player
card in|out | battery MILLIVOLTS | room TEMPERATURE_C HUMIDITY_PERCENT | room off
internet down|up | release VERSION                    the network, the update server and the store's release (tests/fixtures/store)
workers hold|release                                  background jobs wait, as behind busy workers, then run in order
app alert | chrome hidden|shown
gallery PAGE                                          with --demo
```

The board (`main/platform/esp32/diag.cpp`) adds hardware diagnostics. Commands that block answer from a worker thread (`fetch` from its own task), so scripts wait for their `OK` or `ERR` line:

```
stat | tasks | locks                                  heap, stacks, counters, clock, Wi-Fi, boot slot; power locks
sense | sd [DIR]                                      climate sensor and battery; card contents
tone [MS] | mic [MS]                                  a system sound; microphone level and Opus frames
media URL|PATH | media pause|resume|stop|status       the player
fetch URL [SECONDS] | fetch stop                      download, uncompressed, for SECONDS (default 10) from the first byte: bytes, time to it and after it
ota URL|self [abort]                                  write an image (or a copy of the running one) to the other slot
reboot
```

Simulator flags: `--demo`, `--fresh` (first boot), `--unbound` (assistant not bound), `--storage DIR` (keep `/data` and `/sd` in DIR; installed apps go in `DIR/data/apps`).

`tools/board.py` and `tools/simctl.py` expose the same Python API over both transports so one scenario script runs against either.

## Tests

- **Unit tests (`tests/unit/*_test.cpp`):** Host C++ tests against portable code and host fakes; run with `make -C sim test` (and `test-asan` for AddressSanitizer and UBSan).
- **Simulator UI tests (`tests/ui/test_*.py`):** One scenario script per app, plus the shell, toolkit demo, and control gallery. Each drives `build/host/sim` over the console, asserts on `state`, verifies that idle screens present no frames, and saves captures to `build/host/shots/<name>/`. Run all with `make -C sim test-ui`.
- **On-device end-to-end (`tests/board/test_board.py`):** Drives the board over USB using the same console: restart to StandBy, every app, Control Center, banner and ringing, sensors, Wi-Fi and clock, audio, idle frames, and memory floors (with `example.counter` open, installed from `store` via the console when missing), saving captures to `build/board/shots/`. Run with `tools/env.sh python tests/board/test_board.py`.

## Storage

- **Flash partitions:**
  - `nvs`: settings, known networks, alarms, assistant binding.
  - Two OTA slots.
  - `storage`: 2 MB FAT with wear levelling, mounted at `/data` (climate history, Home layout, installed apps, their saved data, and the store's index).
  - `model`: wake-word model.
- **microSD card (`/sd`):** `/sd/music` (MP3) and `/sd/photos` (JPEG, PNG).

## Build

Everything runs in one container image: `espressif/idf:v5.5.3` (Ubuntu 24.04, g++ 13, Python 3.12 with pyserial, ESP-IDF v5.5.3). `tools/env.sh CMD` runs a command inside it with the repository mounted, `tools/idf.sh` wraps `idf.py` there, and both CI jobs use the same image. `sim/Makefile` restarts its build when the compiler changes so objects from different g++ versions never mix.

- **Firmware:** `tools/idf.sh build`
- **Simulator and host tests:** `tools/env.sh make -C sim sim`, `test`, `test-asan`, and `test-ui`
- **Assets:** `tools/gen_fonts.py`, `tools/gen_icons.py`, `tools/gen_photos.py`, `tools/gen_collation.py` (outputs are committed so normal builds need no Python packages)
