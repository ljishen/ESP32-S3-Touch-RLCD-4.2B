#include "wasm/screen.h"

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "core/l10n.h"
#include "svc/notify.h"
#include "sys/app.h"
#include "sys/console.h"
#include "sys/runtime.h"
#include "ui/controls/list_screen.h"
#include "ui/nav_stack.h"
#include "wasm/package.h"
#include "wasm/runtime.h"

namespace wasm {

namespace {

std::string gLastError;

// Most apps compile in well under this (13-62 ms on the board): until then the
// root shows only its title, so a quick load does not flash a "Loading…" row.
constexpr uint32_t kLoadingRowDelayMs = 300;

class AppScreen;

// One launch of an app: what all its screens share.
struct Session {
    std::shared_ptr<const Package> package;  // kept for this launch, also after an update replaced it
    std::unique_ptr<App> app;  // null while the module compiles, and when it did not load
    std::string loadError;
    AppScreen* root = nullptr;  // null once the root screen is destroyed
    bool quitting = false;
    bool slow = false;  // still compiling after kLoadingRowDelayMs: say so
};

// The newest launch. A module compiled for an older one (the shell closed it,
// and may have launched the app again) is dropped: the old root can outlive
// its launch until the shell's next tick.
std::weak_ptr<Session> gCurrent;
// Counts launches, so the compute task skips a compile that a newer launch made
// stale before it started: quick relaunches queue one compile each.
std::atomic<uint32_t> gLaunches{0};

// Tells the user and leaves the app. The quit is posted: this runs inside the
// app's own callbacks, and inside the shell's launch on the simulator, where
// sys::compute runs inline.
void quit(Session& s) {
    if (s.quitting) return;
    s.quitting = true;
    gLastError = s.app != nullptr ? s.app->error() : s.loadError;
    std::fprintf(stderr, "wasm: %s stopped: %s\n", s.package->id.c_str(), gLastError.c_str());
    svc::notify::post({.icon = "bell_fill",
                       .title = L(s.package->nameZh.c_str(), s.package->nameEn.c_str()),
                       .message = L("应用意外退出", "The app quit unexpectedly")});
    sys::post([id = s.package->id] { sys::quitApp(id.c_str()); });
}

class AppScreen : public ui::ListScreen {
public:
    AppScreen(std::shared_ptr<Session> session, int32_t screen)
        : ui::ListScreen(screen == 0 ? L(session->package->nameZh.c_str(), session->package->nameEn.c_str()) : "",
                         screen == 0),
          s_(std::move(session)),
          screen_(screen) {}
    ~AppScreen() override {
        if (s_->root == this) s_->root = nullptr;
    }
    // A change of language keeps the app running: the screen on display describes
    // itself again (the app reads the language as it does); those below it do so
    // when they appear.
    void tick(uint32_t nowMs) override {
        ui::ListScreen::tick(nowMs);
        if (core::language() != language_) reload();
    }
    void build(ui::ListBuilder& b) override {
        language_ = core::language();
        App* app = s_->app.get();
        if (app == nullptr && s_->loadError.empty()) {
            // The module compiles on hal::compute's task.
            setTitle("");
            if (s_->slow) b.row({.title = L("正在载入…", "Loading…")});
            return;
        }
        if (app == nullptr || app->stopped()) return;
        Page page;
        if (!app->build(screen_, page)) return quit(*s_);
        setTitle(std::move(page.title));
        for (SectionSpec& section : page.sections) {
            b.section(std::move(section.header), std::move(section.footer));
            for (RowSpec& spec : section.rows) b.row(toRow(spec));
        }
    }

private:
    std::shared_ptr<Session> s_;
    int32_t screen_;
    core::Language language_ = core::language();  // the one the rows were described in

    ui::Row toRow(RowSpec& spec) {
        ui::Row row{.title = std::move(spec.title), .value = std::move(spec.value)};
        int32_t id = spec.id;
        switch (spec.accessory) {
        case Accessory::None:
            break;
        case Accessory::Chevron:
            row.accessory = ui::Accessory::chevron();
            break;
        case Accessory::SwitchOff:
        case Accessory::SwitchOn:
            row.accessory = ui::Accessory::toggle(spec.accessory == Accessory::SwitchOn,
                                                  [this, id](bool on) {
                                                      // An id-0 switch only shows a state: put it back.
                                                      if (id != 0) send(id, on ? 1 : 0);
                                                      else reload();
                                                  });
            return row;  // the switch is the control; the row itself does not tap
        case Accessory::Checkmark:
            row.accessory = ui::Accessory::checkmark(true);
            break;
        }
        if (id != 0) row.onTap = [this, id] { send(id, 0); };
        return row;
    }

    // The app's title, or on the root without one the app's name in the
    // current language.
    void setTitle(std::string given) {
        if (given.empty() && screen_ == 0) given = L(s_->package->nameZh.c_str(), s_->package->nameEn.c_str());
        if (given.empty() || given == title) return;
        title = std::move(given);
        invalidate();
    }

    void send(int32_t id, int32_t value) {
        App* app = s_->app.get();
        if (app == nullptr || app->stopped()) return;
        if (!app->event(screen_, id, value)) return quit(*s_);
        // Reloads are merged into one rebuild at the end: each rebuild has a full budget.
        bool rebuild = false;
        for (const Request& r : app->takeRequests()) {
            if (app->stopped()) return;  // a Pop's rebuild of the screen below stopped the app
            switch (r.kind) {
            case Request::Kind::Push:
                if (nav()->depth() >= kMaxDepth) {
                    app->stop("more than " + std::to_string(kMaxDepth) + " screens");
                    return quit(*s_);
                }
                nav()->push(std::make_unique<AppScreen>(s_, r.screen));
                break;
            case Request::Kind::Pop:
                // Popped after its transition, never inside this call.
                nav()->pop();
                break;
            case Request::Kind::Reload:
                rebuild = true;
                break;
            }
        }
        if (rebuild && !app->stopped()) reload();
    }
};

}  // namespace

void registerConsole() {
    sys::console::addStateHook([](sys::console::Fields& f) { f.text("wasmError", gLastError); });
    // After a package was copied into or removed from /data/apps. Answers when
    // the read has started; `state` shows appsScanning until it is done.
    sys::console::registerCommand("rescan", [](const sys::console::Args&, sys::console::Writer& out) {
        rescanApps();
        out.line("OK");
    });
}

std::unique_ptr<ui::Screen> makeRoot(std::shared_ptr<const Package> package) {
    auto session = std::make_shared<Session>();
    session->package = package;
    auto root = std::make_unique<AppScreen>(session, 0);
    session->root = root.get();
    gCurrent = session;
    // The file is read here: /data is flash, and the compile runs on a task
    // whose stack is in PSRAM. Compiling is the slow part; until it is done the
    // root shows the app's name, and a "Loading…" row once it takes a while.
    struct Compiled {
        std::vector<uint8_t> bytes;
        std::unique_ptr<App> app;
        std::string error;
    };
    auto compiled = std::make_shared<Compiled>();
    if (!readFile(package->dir + "/app.wasm", kMaxModuleBytes, compiled->bytes)) {
        compiled->error = "app.wasm missing or larger than " + std::to_string(kMaxModuleBytes / 1024) + " KiB";
    }
    sys::after(kLoadingRowDelayMs, [weak = std::weak_ptr<Session>(session)] {
        std::shared_ptr<Session> s = weak.lock();
        if (s == nullptr || s->app != nullptr || !s->loadError.empty() || s->root == nullptr) return;
        s->slow = true;
        s->root->reload();
    });
    sys::compute(
        [compiled, launch = ++gLaunches] {
            if (!compiled->error.empty() || gLaunches != launch) return;
            compiled->app = App::compile(std::move(compiled->bytes), compiled->error);
        },
        [session, compiled] {
            // Destroyed here, on the UI thread, if the user has left meanwhile.
            std::unique_ptr<App> app = std::move(compiled->app);
            if (session->root == nullptr || gCurrent.lock() != session) return;
            if (app == nullptr || !app->instantiate(compiled->error)) {
                session->loadError = compiled->error;
                return quit(*session);
            }
            session->app = std::move(app);
            session->root->reload();
        });
    return root;
}

}  // namespace wasm
