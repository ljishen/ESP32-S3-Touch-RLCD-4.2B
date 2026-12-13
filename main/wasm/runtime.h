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
//   exports
//     rlcd_build(screen)                               screen 0 is the app's root
//     rlcd_event(screen, row id, value)                a tap (value 0) or a switch (0 or 1)
//
// An app that does something it may not (exceeds a limit below, runs past its
// instruction budget, reads outside its memory, adds a row outside rlcd_build,
// navigates inside it)
// is stopped: every later call fails, and error() says why.
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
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
static_assert(kCallBudget >= RLCD_MIN_INSTRUCTIONS);
static_assert(kMaxMemoryPages >= RLCD_MIN_MEMORY_PAGES);
static_assert(kMaxTextBytes >= RLCD_MIN_TEXT_BYTES);
static_assert(kMaxSections >= RLCD_MIN_SECTIONS);
static_assert(kMaxRows >= RLCD_MIN_ROWS);

// What a row shows at its trailing end.
enum class Accessory : int32_t { None = 0, Chevron = 1, SwitchOff = 2, SwitchOn = 3, Checkmark = 4 };

struct RowSpec {
    int32_t id = 0;  // 0: shows text only; otherwise rlcd_event reports it
    std::string title;
    std::string value;
    Accessory accessory = Accessory::None;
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
    // The navigation the app asked for during the last call, in order.
    std::vector<Request> takeRequests();

    // Stops the app for something the system found wrong (it pushed too deep).
    void stop(std::string why) { error_ = std::move(why); }
    bool stopped() const { return !error_.empty(); }
    const std::string& error() const { return error_; }

private:
    App() = default;
    bool call(const char* name, uint32_t argc, uint32_t* argv);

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
    std::vector<Request> requests_;
};

}  // namespace wasm
