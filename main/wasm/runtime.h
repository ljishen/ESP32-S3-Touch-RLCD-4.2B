// The WebAssembly runtime for installed apps, and one running app. UI thread
// only, except App::compile.
//
// The runtime is WAMR's fast interpreter (third_party/wamr). An app is a module
// that imports nothing but the functions below and exports two: the system asks
// it to describe a screen (rlcd_build) and tells it what the user did
// (rlcd_event). While it describes a screen it adds a title, sections and rows;
// while it handles an event it may ask to push or pop a screen or to describe
// the screen again. The C declarations for app authors are in sdk/rlcd.h.
//
//   module rlcd_ui_v1
//     title(text, len)                                 the screen's title
//     section(header, len, footer, len)                starts a card
//     row(id, title, len, value, len, accessory)       adds a row to the card
//     push(screen) | pop() | reload()                  in rlcd_event only; done after it returns
//   module rlcd_sys_v1
//     language() -> 0 Chinese | 1 English
//     log(text, len)                                   a line on the debug log (16 a call)
//   module rlcd_ui_v2 (API level 2)
//     row2(id, icon, title, len, subtitle, len, value, len, accessory)
//                                                      a row with an icon (kIcons) and a second line
//     confirm(tag, title, len, message, len, ok, len, destructive) -> 1 | 0
//     menu(tag, title, len, options, len) -> 1 | 0     options separated by '\n'
//     input(tag, title, len, text, len, max) -> 1 | 0  a text of at most `max` bytes
//                                                      outside rlcd_build and rlcd_visible: asked after
//                                                      the call returns, 0 while another question is open;
//                                                      the answer comes as rlcd_answer(tag, choice)
//     answer_text(buf, cap) -> len                     in rlcd_answer to an input: the text
//   module rlcd_sys_v2 (API level 2)
//     save(data, len) -> 1 | 0                         the app's saved data, replaced whole
//                                                      (with load, kMaxStorageCalls a call)
//     load(buf, cap) -> len | -1                       copies at most cap bytes; -1 when none
//     timer(ms)                                        one rlcd_timer after ms (at least
//                                                      kMinTimerMs), while the app is shown; 0 cancels
//     banner(title, len, message, len) -> 1 | 0        0 within kBannerIntervalMs of the last
//   module rlcd_ui_v3 (API level 3, games)
//     canvas(flags)                                    in rlcd_build: the screen is a canvas
//     frame_every(beats)                               rlcd_frame every 1 to kMaxFrameBeats beats
//     fill(x, y, w, h, color) | frame_rect(...)        in rlcd_frame only, at most kMaxDrawCalls
//     line(x0, y0, x1, y1, color)                      and kFrameDrawBudgetNs: kept as DrawOps and
//                                                      drawn after it returns
//     disc(cx, cy, r, color) | ring(cx, cy, r, color)
//     text(x, y, text, len, size, color)
//     sprite_set(id, w, h, bits, len)                  any call, kept until set again; not in
//                                                      rlcd_frame once that frame drew it
//     sprite(id, x, y, color)                          in rlcd_frame only, as the calls above
//   module rlcd_sys_v3 (API level 3)
//     millis() -> ms since boot | random() -> 32 bits
//     time() -> UTC seconds (i64), 0 while the clock is not set
//     utc_offset(time) -> seconds the zone in Settings is ahead of UTC at that time (an i64)
//                                                      (kMaxZoneCalls a call)
//   exports
//     rlcd_build(screen)                               screen 0 is the app's root
//     rlcd_event(screen, row id, value)                a tap (value 0) or a switch (0 or 1)
//     rlcd_answer(tag, choice)                         confirm: 1 or 0; menu: the option from 0,
//                                                      or -1; input: the text's length, or -1.
//                                                      Needed by an app that imports a question
//     rlcd_timer()                                     needed by an app that imports timer
//     rlcd_visible(screen, shown)                      optional: the screen came on display (1)
//                                                      or left it (0); no navigation or question
//     rlcd_frame(screen, ms)                           needed by an app that imports canvas: draw
//     rlcd_touch(screen, phase, x, y)                  optional: a touch on a canvas
//
// An app that does something it may not (exceeds a limit below, runs past its
// instruction budget, reads outside its memory, adds a row outside rlcd_build,
// navigates inside it)
// is stopped: every later call fails, and error() says why.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "core/app_manifest.h"

// The floors installed apps may count on (RLCD_MIN_*), and not the app side.
#define RLCD_GUARANTEES_ONLY
#include "../../sdk/rlcd.h"
#undef RLCD_GUARANTEES_ONLY

struct WASMModuleCommon;
struct WASMModuleInstanceCommon;
struct WASMExecEnv;

namespace wasm {

// Limits that keep one app from taking the device or the UI thread. Those an
// app may count on have a floor in sdk/rlcd.h (RLCD_MIN_*): a limit here may be
// raised, never set below its floor, which the static_asserts below hold.
inline constexpr size_t kMaxModuleBytes = core::kMaxAppModuleBytes;
inline constexpr uint32_t kMaxMemoryPages = 4;       // 256 KiB of linear memory, in PSRAM
inline constexpr uint32_t kStackBytes = 16 * 1024;   // the interpreter's operand and call stack
// Interpreted instructions per call: about 43 ms on the board, which runs
// about 5.8 million a second (a loop of loads, adds and stores). A call into
// the system counts as one, so a loop that only calls imports runs about ten
// times longer: about 0.4 s measured with a short log line, more with long texts.
inline constexpr int kCallBudget = 250'000;
inline constexpr size_t kMaxTextBytes = 256;         // a title, value, header or footer
inline constexpr size_t kMaxSections = 16;           // per screen
inline constexpr size_t kMaxRows = 64;               // per screen, across its sections
inline constexpr size_t kMaxRequests = 8;            // navigation requests per call
inline constexpr size_t kMaxSaveBytes = 8 * 1024;    // an app's saved data
// Calls of save and load together in one call into the app: each copies up to
// kMaxSaveBytes, so the instruction budget alone would let a loop of them hold
// the UI thread for seconds.
inline constexpr int kMaxStorageCalls = 64;
// Calls of utc_offset in one call: each takes the board up to 0.1 ms, so the
// instruction budget alone would let a loop of them hold the UI thread for seconds.
inline constexpr int kMaxZoneCalls = 128;
inline constexpr size_t kMaxMenuOptions = 4;   // with a title, the most ui::ActionSheet fits on screen
inline constexpr uint32_t kMinTimerMs = RLCD_TIMER_MIN_MS;
inline constexpr uint32_t kBannerIntervalMs = RLCD_BANNER_INTERVAL_MS;
inline constexpr int32_t kIcons = 16;                // row2 icons 1 to kIcons (screen.cpp); 0 is none
// Level 3. A frame's budget: about 17 ms of the 31 ms beat at the rate above,
// which leaves the beat the drawing, the present and the network their time.
inline constexpr int kFrameBudget = 100'000;
inline constexpr size_t kMaxDrawCalls = 512;  // per frame
// The drawing of a frame on the UI thread, as RLCD_DRAW_NS_* count it: about
// two thirds of a beat. Without it 512 full-screen lines took the board 505 ms
// a frame, all that time without a touch or a gesture.
inline constexpr uint64_t kFrameDrawBudgetNs = 20'000'000;
inline constexpr int32_t kMaxFrameBeats = RLCD_MAX_FRAME_BEATS;
inline constexpr int32_t kTextSizes = 3;      // RLCD_TEXT_SMALL to RLCD_TEXT_TITLE
// rlcd_save in rlcd_frame or rlcd_touch, which come at the frame rate: a game
// that saved each one would keep a worker and the flash writing without end.
inline constexpr uint32_t kFrameSaveIntervalMs = RLCD_FRAME_SAVE_INTERVAL_MS;
inline constexpr int32_t kMaxRadius = RLCD_MAX_RADIUS;  // keeps a disc's float arithmetic exact (screen.cpp)
inline constexpr int32_t kMaxSprites = 64;
inline constexpr int32_t kMaxSpriteSize = 128;  // width and height
inline constexpr size_t kMaxSpriteBytes = (kMaxSpriteSize + 7) / 8 * kMaxSpriteSize;
static_assert(kCallBudget >= RLCD_MIN_INSTRUCTIONS);
static_assert(kFrameBudget >= RLCD_MIN_FRAME_INSTRUCTIONS);
static_assert(kMaxDrawCalls >= RLCD_MIN_DRAW_CALLS);
static_assert(kFrameDrawBudgetNs >= uint64_t{RLCD_MIN_FRAME_DRAW_US} * 1000);
static_assert(kMaxSprites >= RLCD_MIN_SPRITES);
static_assert(kMaxSpriteSize >= RLCD_MIN_SPRITE_SIZE);
static_assert(kMaxMemoryPages >= RLCD_MIN_MEMORY_PAGES);
static_assert(kMaxTextBytes >= RLCD_MIN_TEXT_BYTES);
static_assert(kMaxSections >= RLCD_MIN_SECTIONS);
static_assert(kMaxRows >= RLCD_MIN_ROWS);
static_assert(kMaxSaveBytes >= RLCD_MIN_SAVE_BYTES);
static_assert(kMaxStorageCalls >= RLCD_MIN_STORAGE_CALLS);
static_assert(kMaxZoneCalls >= RLCD_MIN_ZONE_CALLS);
static_assert(kMaxMenuOptions >= RLCD_MIN_MENU_OPTIONS);
static_assert(core::kMaxAppRoutes == RLCD_MAX_ROUTES);

// What a row shows at its trailing end.
enum class Accessory : int32_t { None = 0, Chevron = 1, SwitchOff = 2, SwitchOn = 3, Checkmark = 4 };

struct RowSpec {
    int32_t id = 0;  // 0: shows text only; otherwise rlcd_event reports it
    std::string title{};
    std::string value{};
    Accessory accessory = Accessory::None;
    int32_t icon = 0;  // 1 to kIcons, 0 for none
    std::string subtitle{};
};

struct SectionSpec {
    std::string header;
    std::string footer;
    std::vector<RowSpec> rows;
};

// A screen as the app described it.
struct Page {
    std::string title;
    std::vector<SectionSpec> sections;
    bool canvas = false;     // rlcd_canvas: a game's screen, drawn each frame
    bool guardExit = false;  // RLCD_CANVAS_GUARD_EXIT
};

// Level 3's numbers, as sdk/rlcd.h gives them to apps: they never change.
inline constexpr int32_t kCanvasGuardExit = 1;  // RLCD_CANVAS_GUARD_EXIT
inline constexpr int32_t kPaper = 0, kInk = 1;  // RLCD_PAPER, RLCD_INK
enum class TouchPhase : int32_t { Down = 0, Move = 1, Up = 2, Cancel = 3 };  // RLCD_TOUCH_*

// One drawing call of a frame, as the app made it (level 3).
struct DrawOp {
    enum class Kind : uint8_t { Fill, FrameRect, Line, Disc, Ring, Text, Sprite };
    Kind kind = Kind::Fill;
    bool ink = true;
    uint8_t size = 0;  // Text: RLCD_TEXT_*
    // x, y, w, h | x0, y0, x1, y1 | cx, cy, r | x, y | x, y, id, the sprite's version
    int32_t a = 0, b = 0, c = 0, d = 0;
    // Text: its bytes in Drawing::text. Sprite: the width and height it was
    // counted at for the draw budget, which a later sprite_set may exceed.
    uint32_t textAt = 0, textLen = 0;
    bool operator==(const DrawOp&) const = default;
};

// A frame's drawing. The texts are kept end to end in one string, not one
// allocation each, and App::frame reserves both buffers past
// CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL (2048), so they are in PSRAM from the
// start: smaller, they would take internal RAM, on each canvas screen.
struct Drawing {
    std::vector<DrawOp> ops;
    std::string text;
    bool operator==(const Drawing&) const = default;
};

struct Request {
    enum class Kind : uint8_t { Push, Pop, Reload };
    Kind kind;
    int32_t screen = 0;  // Push
};

// A question the app asked, put to the user after the call returned.
struct Question {
    enum class Kind : uint8_t { Confirm, Menu, Input };
    Kind kind = Kind::Confirm;
    int32_t tag = 0;
    std::string title{};
    std::string message{};               // Confirm
    std::string text{};                  // Confirm: the button; Input: the initial text
    std::vector<std::string> options{};  // Menu
    bool destructive = false;          // Confirm
    size_t maxBytes = 0;               // Input
};

// What an app reaches beyond its screens, provided by the system (screen.cpp).
// Each runs on the UI thread, inside the app's call.
struct Services {
    std::function<bool(std::vector<uint8_t> data)> save;
    std::function<bool(std::vector<uint8_t>& out)> load;  // false when nothing is saved
    std::function<void(uint32_t ms)> timer;               // 0 cancels
    std::function<void(std::string title, std::string message)> banner;
    std::function<int64_t()> time{};                      // UTC seconds, 0 while unset
    std::function<int(int64_t utc)> utcOffset{};
};

// Takes the runtime's pool (kPoolBytes in one block of PSRAM) and starts the
// runtime. At boot: hours later, photos and downloads may have left no free
// block that large. A launch tries again if this failed.
bool startRuntime();

class App {
public:
    // Checks and compiles a module, the slow part of a launch. Any thread: the
    // shell runs it on hal::compute's task, so it must not touch the flash.
    // Returns null with the reason in `error`.
    static std::unique_ptr<App> compile(std::vector<uint8_t> bytes, std::string& error);
    // Instantiates a compiled module, on the thread that will call it (the UI
    // thread). False with the reason in `error`; the app is then not usable.
    bool instantiate(std::string& error);
    // compile, then instantiate.
    static std::unique_ptr<App> load(std::vector<uint8_t> bytes, std::string& error);
    ~App();
    App(const App&) = delete;
    App& operator=(const App&) = delete;

    // Asks the app to describe `screen` into `out`; `framed`: in a frame's
    // place, with a frame's budget and save limit. False when the app has stopped.
    bool build(int32_t screen, Page& out, bool framed = false);
    // Reports a tap or a switch change. False when the app has stopped.
    bool event(int32_t screen, int32_t id, int32_t value);
    // Answers the open question (Input: `text` with choice its length, or -1).
    bool answer(int32_t tag, int32_t choice, std::string text = {});
    // The timer's call. False when the app has stopped.
    bool timer();
    // A screen came on display or left it; nothing for an app without rlcd_visible.
    bool visible(int32_t screen, bool shown);
    // Level 3: a canvas's frame, its drawing into `out`; a touch on it (nothing
    // for an app without rlcd_touch). False when the app has stopped.
    bool frame(int32_t screen, int32_t ms, Drawing& out);
    bool touch(int32_t screen, int32_t phase, int32_t x, int32_t y);
    // rlcd_frame_every: frames come every this many beats.
    int32_t frameBeats() const { return frameBeats_; }
    // A sprite the app set: rows padded to bytes, MSB first. Null bits when unset.
    struct Sprite {
        const uint8_t* bits = nullptr;
        uint16_t width = 0, height = 0;
    };
    Sprite sprite(int32_t id) const;
    // The navigation the app asked for during the last call, in order.
    std::vector<Request> takeRequests();
    // The question it asked during the last call, if any.
    std::optional<Question> takeQuestion();
    void setServices(Services services) { services_ = std::move(services); }
    // The highest API level whose imports the module uses (1 to 3).
    int importLevel() const { return importLevel_; }

    // Stops the app for something the system found wrong (it pushed too deep).
    void stop(std::string why) { error_ = std::move(why); }
    bool stopped() const { return !error_.empty(); }
    const std::string& error() const { return error_; }

private:
    App() = default;
    // Which export is running: what the imports may do depends on it.
    // CanvasBuild: rlcd_build in a frame's place, for a reload a frame or touch
    // asked for, which they can do each time: on their terms.
    enum class In : uint8_t { None, Build, CanvasBuild, Event, Answer, Timer, Visible, Frame, Touch };
    bool call(In in, const char* name, uint32_t argc, uint32_t* argv, int budget = kCallBudget);

    WASMModuleCommon* module_ = nullptr;
    WASMModuleInstanceCommon* instance_ = nullptr;
    WASMExecEnv* env_ = nullptr;
    std::string error_;

    // Filled by the imports.
    friend struct Natives;
    Page* page_ = nullptr;  // set during rlcd_build only
    size_t rows_ = 0;
    int logs_ = 0;  // log lines in this call
    int storageCalls_ = 0;  // save and load in this call
    int zoneCalls_ = 0;     // utc_offset in this call
    std::optional<std::vector<uint8_t>> saved_;  // what it saved or loaded last: the flash is read once
    std::vector<Request> requests_;
    In in_ = In::None;
    Services services_;
    std::optional<Question> question_;  // asked in this call
    bool asking_ = false;               // a question waits for its answer
    std::string answerText_;            // during rlcd_answer to an input
    bool hasVisible_ = false;
    bool hasTouch_ = false;
    int importLevel_ = 1;
    Drawing* draws_ = nullptr;  // set during rlcd_frame only
    uint64_t drawNs_ = 0;       // of this frame's drawing, as RLCD_DRAW_NS_* count it
    // Sprites, in one allocation made at the first rlcd_sprite_set: its size
    // takes it to PSRAM, so an app without sprites holds none of it.
    struct SpriteSlot {
        uint16_t width = 0, height = 0;  // 0 while unset
        uint32_t version = 0;            // DrawOp::d: a sprite set again draws anew
        uint32_t drawnInFrame = 0;       // frames_ when rlcd_sprite last drew it
    };
    struct Sprites {
        std::array<SpriteSlot, kMaxSprites> slots{};
        uint8_t bits[kMaxSprites][kMaxSpriteBytes];
    };
    std::unique_ptr<Sprites> sprites_;
    uint32_t spriteVersion_ = 0;
    uint32_t frames_ = 0;  // rlcd_frame calls so far
    uint32_t lastFrameSaveMs_ = 0;  // the last save kept in rlcd_frame, rlcd_touch or a CanvasBuild
    bool frameSaved_ = false;
    int32_t frameBeats_ = 1;
    uint32_t lastBannerMs_ = 0;
    bool bannered_ = false;
};

}  // namespace wasm
