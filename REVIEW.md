# Review rules

Read this before reviewing a change to this repo. The firmware runs on one board (ESP32-S3, 8 MB PSRAM, 16 MB flash,
dual core) that people use every day and update over the air. Most past defects only showed up on the board, because
the simulator runs `sys::async` inline and fakes every device. Read `docs/ARCHITECTURE.md` for the layers and the
threading rule. When a rule here names a constant, the code is the source of truth; if they disagree, report that.

## Goals

- No animation frame takes longer than its slot: `kFrameMs` (`sys/ui_loop.cpp`). A change to what is drawn or animated
  gives `worst_frame_us` from `perf` on the board.
- Every line a change adds has a reason to be there; one that has none is a `nit`.

## Severity

`important`: a wrong result a user or a field device can hit. On this project that includes:
- a reset (TWDT panic, assert, stack overflow, cache-frozen assert), a hang, or a UI freeze a user can see;
- UI state touched off the UI thread, or `svc` depending on what ARCHITECTURE.md "Dependency direction" does not allow;
- an unbounded loop, wait or allocation driven by network, SD card or NVS data;
- a change that breaks a device updated from an earlier release (partitions, NVS namespaces and keys, settings values,
  saved indexes: what v1.0.0 and later wrote must read back; and the v2/v3 LVGL partition table);
- a retry or timeout change that can spin, never end, or give up on a recoverable network;
- an awake hold (`hal::sys::holdAwake`) left held, or light sleep allowed during a transfer or stream;
- generated text the model or user reads (MCP tool descriptions) that no longer matches the table it describes;
- something the user can do on the device that the assistant cannot reach: a screen or tab with no route in
  `AppInfo::routes`, a Settings page linked from the root or General with a factory instead of a route, a
  setting the assistant should change but does not (each key in `svc/settings.h` is changed by a tool or listed
  as not offered, with why, in `svc/mcp.cpp`; the `assistant-settings` guard checks the listing);
- a commit message that claims a board result the change did not get (see Evidence).

`nit`: naming, wording, a comment that says what instead of why, a one-place style slip, a redundant
`sdkconfig.defaults` line equal to the IDF default, dead code or an unused include/`PRIV_REQUIRES`.

Not findings: anything the host tests already prove, or style the project does not ask for (see ARCHITECTURE.md
Conventions: C++20, no exceptions, no RTTI).

## Threads, watchdog, stacks

- UI state only on the UI thread (the main task, `sys/` loop). Services lock their mutex, bump the version, call
  `hal::wakeUi()`. Work for the UI goes through `sys::post`; blocking work through `sys::async` / `hal::worker`.
  Why: host tests cannot catch a race here, `sys::async` runs inline on the simulator.
- No long loop on the UI thread or in a timer callback. A core busy for the TWDT timeout (IDF default 5 s) starves
  its idle task, and `CONFIG_ESP_TASK_WDT_PANIC=y` makes that a reset.
  Precedent: alarm tone synthesis (`svc/sounds.cpp` `synthesise`, run lazily by `pcm()` from `alarms` ringing) held
  the UI thread past the watchdog with `sin` per sample; it now uses a rotating phasor. Flag any new per-sample
  `sin`/`exp`/`pow`, decode, or file/network call reachable from the UI thread.
- A task that can loop without blocking must yield. `platform/esp32/voice.cpp` ends each loop with `vTaskDelay(1)`
  because during an OTA flash write the mic backlog never empties and IDLE1 starved. Tasks on core 1 at priority
  above idle (media 4, voice/speech 5, audio 18) need the same care.
- There are only `kWorkerCount = 2` workers (`platform/esp32/platform.cpp`) with a queue of 32, and `hal::worker`
  blocks on a full queue (`portMAX_DELAY`). Do not post from the UI thread in a way that can fill it; precedent:
  `svc/photos.cpp` `serveOne` serves the newest request and re-posts itself via `sys::post`, never queues one job per
  request. HTTP transfers go through `sys::transfer`, which keeps one worker for all of them; flag a
  transfer on `sys::async`, and any other job that blocks for minutes.
- `hal::http::perform` holds a global `transferMutex` (`platform/esp32/http.cpp`): one HTTP transfer at a time.
  A new long transfer delays weather, SNTP-adjacent fetches and update checks; check it is bounded.
- PSRAM stacks: `xTaskCreatePinnedToCoreWithCaps(..., MALLOC_CAP_SPIRAM)` is used for `media` (16 K, media.cpp),
  `voice` (32 K) and `speech` (24 K) (voice.cpp), the console `fetch` task (12 K, diag.cpp), and `compute`
  (8 K, platform.cpp; `hal::compute`, which compiles installed apps). Code on these
  tasks must never write or mmap flash: no `hal::kv`/settings writes, no `/data` FAT writes, no OTA, no
  `esp_srmodel_init` (done in `board::voiceInit` before the tasks start for this reason). IDF asserts
  (`s_task_stack_is_sane_when_cache_frozen`). Flag any new call path from these tasks into `svc::settings`, `hal::fs`
  on `/data`, `hal::kv`, or `hal::ota`. Workers (`kWorkerStackBytes = 12 K`) and the UI task stay in internal RAM.
- A task created with caps is deleted with `vTaskDeleteWithCaps` (diag.cpp `fetchTask`), and the task body must
  destroy its locals before that call (it does not return). Plain `vTaskDelete` leaks the PSRAM stack.
- Stack sizes: new or deeper code on a fixed-stack task (`console` 3072, `buttons`/`touch` 3072, `audio` 4096,
  event task 3072, IPC 2048, main 12288 in `sdkconfig.defaults`) needs the `tasks` headroom from the board.
  Precedent: IPC at 1280 had 300 B left while ringing. No large arrays on the stack; FATFS LFN is on the heap.

## Memory

- Internal RAM is what runs out (TLS, Wi-Fi DMA buffers, drivers). `SPIRAM_MALLOC_ALWAYSINTERNAL=2048` and
  `RESERVE_INTERNAL=98304`: allocations of 2 KB or more go to PSRAM. Flag new internal-only allocations
  (`MALLOC_CAP_INTERNAL`, `MALLOC_CAP_DMA`, static `.bss` arrays without `EXT_RAM_BSS_ATTR`), and any change to the
  Wi-Fi/lwIP/mbedTLS buffer settings without a board measurement during a TLS transfer.
- Floors in `tests/board/test_board.py` `step_memory` (run with the installed counter app open; the step installs
  it from the store when the board lacks it): `INTERNAL_FLOOR = 32 KiB` on the least-ever internal free (`internal_min`),
  `PSRAM_FLOOR = 4 MiB` on PSRAM free and least-ever free (`psram_min`), `ui_stack_left >= 2048`,
  `worker_stack_left >= 1024`, every task >= 400 B. Lowering a floor is `important` unless the commit explains why with numbers.
- App image must fit the `ota_0`/`ota_1` slot in `partitions.csv` (`tools/review.sh` fails above its `image_limit_pct`). Report the new size when a change adds a library or asset.

## Untrusted input (network, SD card, NVS, console)

- Bound every length and count read from outside: `hal::http::Request::maxBodyBytes` (64 KB default unless
  `onData` streams), HLS playlists (`core/hls`), TS packets (whole 188-byte packets only), ID3 tags (UTF-16 surrogate
  pairs checked in media.cpp), JSON (`core/json.cpp`), photo dimensions, file names on `/sd`.
- Fixed-size C fields are not NUL-terminated: `wifi_config_t` ssid is 32 bytes and password 64; copy with
  `memcpy(min(...))` as `platform/esp32/wifi.cpp` `join` does, never `strlcpy`, which truncates the last byte.
- Index lookups must check `end()`: `svc/mcp.cpp` `screenOpen` with `std::find_if` then `== gScreens.end()`.
  Model-supplied MCP arguments are untrusted input.
- NVS strings are at most 4000 bytes: keep a `static_assert` like `svc/alarms.cpp`
  (`kMaxAlarms * (80 + kMaxLabelLength * 6) < 4000`) for any list stored as one string. Cap list sizes on load too
  (`kMaxKnown` in `svc/network.cpp`).
- Numeric parsing: check overflow and range (`parseVersion` in `svc/update.cpp`; `console::parseInt` with limits
  as in `cmdFetch`). Versions decide whether a device installs an image.

## Time

- Internally UTC epoch seconds `int64_t`; the RTC holds UTC (`rtc_utc` flag in `svc/clock.cpp` for v2/v3 devices
  whose RTC held local time). Convert with `clock::toLocal` only for display and alarm matching.
- Alarms must survive DST gaps, clock jumps and late ticks: `svc/alarms.cpp` checks every `kTickMs = 30 s` and looks
  back `kLateSeconds = 60` so a skipped local minute still rings once (`firedMinute`). A change to matching needs a
  host test across a DST transition and a backwards clock set.
- Durations use `hal::millis()` (uint32, wraps at 49.7 days): compare by subtraction (`hal::millis() - start > x`),
  never `now > deadline`. Countdowns must clamp at zero.

## Network: timeouts and retries

- Every blocking network call has a timeout and a cancel path (`Request::timeoutMs`, default 10 s; `cancelled`).
- Retries back off and end. Pattern: `svc/update.cpp` `kStallMs = 15 s`, pauses doubling to `kMaxPauseMs = 15 s`,
  give up after `kGiveUpMs = 180 s` without a new byte, Range resume, sha256 across attempts checked against
  `latest.json`, 4xx fails at once. Clock sync: `kSyncTimeoutMs`, retry `kRetryMs = 5 min`.
- Assume slow, stalling links (mainland China to GitHub CDN and foreign radio). A change that turns a stall into an
  instant error, or a fixed retry into a tight loop, is `important`.
- Streams detect stalls by data arriving, not by time since start (media.cpp `kStallMs`, `kHlsStallTargets = 3`
  target durations). Check where the timestamp is updated; a past bug put it in the wrong place.

## OTA and field compatibility

- `partitions.csv`: never reorder, resize or rename. OTA does not rewrite the table. Devices from the LVGL firmware
  (v2, v3) keep their old table, where `storage` is called `assets`: `platform/esp32/storage.cpp` `storageInit`
  falls back to it. Code that looks up a partition by label must handle both tables.
- `storageInit` never erases NVS on init failure (it holds Wi-Fi credentials). Adding `nvs_flash_erase` is `important`.
- NVS namespaces and keys are a stored format: keys in `svc/settings.h` `namespace key` (NVS keys are at most 15
  characters), `alarms`/`list`, `clock`/`rtc_utc`, network `known`. Renaming a key, changing a value's type or
  meaning, or deleting a migration needs a stated reason; a saved index into a table (`radio_last` into the station
  list) changes meaning when the table is reordered and the commit must say so.
- Rollback: `CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE`; `svc/update.cpp` confirms the image after `kConfirmAfterMs = 10 s`.
  Anything that can crash later than that on every boot bricks into a reset loop with no rollback.
- `sdkconfig` is not tracked; only `sdkconfig.defaults`. Release = `PROJECT_VER` in `CMakeLists.txt` + tag `vX.Y.Z`
  (CI checks the tag against `dist/latest.json`).

## Power

- CPU drops to 40 MHz and light-sleeps after 3 idle ticks (`esp_pm_configure` in platform.cpp). Transfers and
  streams hold the CPU awake (`hal::sys::holdAwake` in http.cpp, media.cpp); every exit path must release it.
  The `locks` console command shows held locks.
- An idle screen presents no frames (`step_idle` on the board and the idle checks in `tests/ui`). A `tick()` that invalidates
  without a version change drains the battery.

## Generated and shared tables

- What the assistant can open comes from the app table: `self.screen.open` is built from `sys::AppInfo::routes`, and
  Settings' routes from `kPages` in `apps/settings/root.cpp`, which the root and General link through. Do not
  hand-copy page lists or ids into description strings; the model reads them as instructions.
- Fonts and icons are generated (`tools/gen_fonts.py`, `gen_icons.py`); a hand edit to `main/gfx/assets/` is lost.

## Evidence a change needs

State in the commit body what ran and the numbers. Missing evidence for the change's kind is `important`.
- Portable code (`core`, `gfx`, `ui`, `svc` logic): `tools/env.sh make -C sim test test-asan`; UI also
  `make -C sim sim test-ui` and a look at `build/host/shots/`.
- Anything under `main/platform/esp32/`, task, stack, memory or `sdkconfig.defaults` change: firmware build plus
  `tools/env.sh python tests/board/test_board.py` every step, with internal least-ever and stack headroom quoted.
- Threads, locks, timing between UI and services: board test plus the exact scenario on the board; host tests do
  not count (inline `sys::async`).
- Streaming and network retry: a soak on the board (each radio stream about 120 s without the queue running dry;
  a download with Wi-Fi cut mid-way, as in `2d6c752`).
- Assistant and MCP tools: a test against the real XiaoZhi service on the board, with the spoken requests used.
- OTA, partitions, NVS keys, migrations: an update over the air from the previous release onto a device with saved
  settings, and the first boot after it.
- Temporary probe code (extra console commands, traffic logs) is removed before commit.
