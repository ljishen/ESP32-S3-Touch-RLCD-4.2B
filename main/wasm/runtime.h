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
//   exports
//     rlcd_build(screen)                               screen 0 is the app's root
//     rlcd_event(screen, row id, value)                a tap (value 0) or a switch (0 or 1)
//     rlcd_answer(tag, choice)                         confirm: 1 or 0; menu: the option from 0,
//                                                      or -1; input: the text's length, or -1.
//                                                      Needed by an app that imports a question
//     rlcd_timer()                                     needed by an app that imports timer
//     rlcd_visible(screen, shown)                      optional: the screen came on display (1)
//                                                      or left it (0); no navigation or question
//
// An app that does something it may not (exceeds a limit below, runs past its
// instruction budget, reads outside its memory, adds a row outside rlcd_build,
// navigates inside it)
// is stopped: every later call fails, and error() says why.
#pragma once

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
inline constexpr size_t kMaxMenuOptions = 4;   // with a title, the most ui::ActionSheet fits on screen
inline constexpr uint32_t kMinTimerMs = RLCD_TIMER_MIN_MS;
inline constexpr uint32_t kBannerIntervalMs = RLCD_BANNER_INTERVAL_MS;
inline constexpr int32_t kIcons = 16;                // row2 icons 1 to kIcons (screen.cpp); 0 is none
static_assert(kCallBudget >= RLCD_MIN_INSTRUCTIONS);
static_assert(kMaxMemoryPages >= RLCD_MIN_MEMORY_PAGES);
static_assert(kMaxTextBytes >= RLCD_MIN_TEXT_BYTES);
static_assert(kMaxSections >= RLCD_MIN_SECTIONS);
static_assert(kMaxRows >= RLCD_MIN_ROWS);
static_assert(kMaxSaveBytes >= RLCD_MIN_SAVE_BYTES);
static_assert(kMaxStorageCalls >= RLCD_MIN_STORAGE_CALLS);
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
};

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

    // Asks the app to describe `screen` into `out`. False when the app has stopped.
    bool build(int32_t screen, Page& out);
    // Reports a tap or a switch change. False when the app has stopped.
    bool event(int32_t screen, int32_t id, int32_t value);
    // Answers the open question (Input: `text` with choice its length, or -1).
    bool answer(int32_t tag, int32_t choice, std::string text = {});
    // The timer's call. False when the app has stopped.
    bool timer();
    // A screen came on display or left it; nothing for an app without rlcd_visible.
    bool visible(int32_t screen, bool shown);
    // The navigation the app asked for during the last call, in order.
    std::vector<Request> takeRequests();
    // The question it asked during the last call, if any.
    std::optional<Question> takeQuestion();
    void setServices(Services services) { services_ = std::move(services); }
    // The highest API level whose imports the module uses (1 or 2).
    int importLevel() const { return importLevel_; }

    // Stops the app for something the system found wrong (it pushed too deep).
    void stop(std::string why) { error_ = std::move(why); }
    bool stopped() const { return !error_.empty(); }
    const std::string& error() const { return error_; }

private:
    App() = default;
    // Which export is running: what the imports may do depends on it.
    enum class In : uint8_t { None, Build, Event, Answer, Timer, Visible };
    bool call(In in, const char* name, uint32_t argc, uint32_t* argv);

    std::vector<uint8_t> bytes_;  // WAMR keeps pointers into the module's bytes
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
    std::optional<std::vector<uint8_t>> saved_;  // what it saved or loaded last: the flash is read once
    std::vector<Request> requests_;
    In in_ = In::None;
    Services services_;
    std::optional<Question> question_;  // asked in this call
    bool asking_ = false;               // a question waits for its answer
    std::string answerText_;            // during rlcd_answer to an input
    bool hasVisible_ = false;
    int importLevel_ = 1;
    uint32_t lastBannerMs_ = 0;
    bool bannered_ = false;
};

}  // namespace wasm
