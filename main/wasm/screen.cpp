#include "wasm/screen.h"

#include <cstdio>
#include <string>
#include <string_view>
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

// One launch of an app: what all its screens share.
struct Session {
    const Package* package = nullptr;
    std::unique_ptr<App> app;  // null when the module did not load
    std::string loadError;
    bool quitting = false;
};

// Tells the user and leaves the app. The quit is posted: this runs inside the
// app's own callbacks, and inside the shell's launch when the module did not load.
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

class AppScreen;
AppScreen* gVisible = nullptr;  // for the debug console

class AppScreen : public ui::ListScreen {
public:
    AppScreen(std::shared_ptr<Session> session, int32_t screen)
        : ui::ListScreen(screen == 0 ? L(session->package->nameZh.c_str(), session->package->nameEn.c_str()) : "",
                         screen == 0),
          s_(std::move(session)),
          screen_(screen) {}
    ~AppScreen() override {
        if (gVisible == this) gVisible = nullptr;
    }

    void onAppear() override {
        gVisible = this;
        ListScreen::onAppear();
    }
    void onDisappear() override {
        if (gVisible == this) gVisible = nullptr;
    }

    void build(ui::ListBuilder& b) override {
        App* app = s_->app.get();
        if (app == nullptr || app->stopped()) return;
        Page page;
        if (!app->build(screen_, page)) return quit(*s_);
        if (!page.title.empty() && page.title != title) {
            title = std::move(page.title);
            invalidate();
        }
        for (SectionSpec& section : page.sections) {
            b.section(std::move(section.header), std::move(section.footer));
            for (RowSpec& spec : section.rows) b.row(toRow(spec));
        }
    }

private:
    std::shared_ptr<Session> s_;
    int32_t screen_;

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

std::string joined(const sys::console::Args& args) {
    std::string text;
    for (size_t i = 1; i < args.size(); ++i) {
        if (!text.empty()) text += ' ';
        text += args[i];
    }
    return text;
}

// `arow TITLE` (or `arow #INDEX`) scrolls that row of the installed app on
// screen into view and answers "OK at X Y", its centre; `arows` lists the rows
// as "title=value|...", with [on] or [off] after a switch. As `srow` in Settings.
void cmdRow(const sys::console::Args& args, sys::console::Writer& out) {
    std::string title = joined(args);
    if (gVisible == nullptr || title.empty()) {
        out.line("ERR usage: arow TITLE | #INDEX (with an installed app on screen)");
        return;
    }
    gVisible->layoutIfNeeded();
    ui::ListView& list = gVisible->list();
    int index = -1;
    if (title[0] == '#') sys::console::parseInt(std::string_view(title).substr(1), index);
    for (size_t i = 0; i < list.rowCount(); ++i) {
        if (index >= 0 ? static_cast<int>(i) != index : list.row(i).title != title) continue;
        core::Rect frame = list.rowFrame(i);
        gVisible->scroll().reveal(frame.y - 8, frame.h + 16, false);
        core::Point centre = list.toScreen({frame.midX(), frame.midY()});
        out.line("OK at " + std::to_string(centre.x) + " " + std::to_string(centre.y));
        return;
    }
    out.line("ERR no row titled " + title);
}

void cmdRows(const sys::console::Args&, sys::console::Writer& out) {
    if (gVisible == nullptr) {
        out.line("ERR no installed app on screen");
        return;
    }
    std::string text;
    ui::ListView& list = gVisible->list();
    for (size_t i = 0; i < list.rowCount(); ++i) {
        const ui::Row& row = list.row(i);
        if (i > 0) text += '|';
        text += row.title + "=" + row.value;
        if (row.accessory.kind == ui::Accessory::Kind::Switch) text += row.accessory.on ? "[on]" : "[off]";
    }
    out.line("OK " + text);
}

}  // namespace

void registerConsole() {
    sys::console::addStateHook([](sys::console::Fields& f) { f.text("wasmError", gLastError); });
    sys::console::registerCommand("arow", cmdRow);
    sys::console::registerCommand("arows", cmdRows);
}

std::unique_ptr<ui::Screen> makeRoot(const Package& package) {
    auto session = std::make_shared<Session>();
    session->package = &package;
    std::vector<uint8_t> bytes;
    if (!readFile(package.dir + "/app.wasm", kMaxModuleBytes, bytes)) {
        session->loadError = "app.wasm missing or larger than " + std::to_string(kMaxModuleBytes / 1024) + " KiB";
    } else {
        session->app = App::load(std::move(bytes), session->loadError);
    }
    auto root = std::make_unique<AppScreen>(session, 0);
    if (session->app == nullptr) quit(*session);
    return root;
}

}  // namespace wasm
