#include "apps/music/music_app.h"

#include <cstring>
#include <string>

#include "apps/music/format.h"
#include "apps/music/now_playing.h"
#include "apps/music/tabs.h"
#include "apps/music/widgets.h"
#include "core/l10n.h"
#include "gfx/icons.h"
#include "svc/audio.h"
#include "sys/console.h"
#include "ui/controls/tab_bar.h"

namespace app::music {

namespace {

namespace m = ui::metrics;
namespace audio = svc::audio;

// Paper under the mini player and the tab bar. The tab bar floats over the list
// by itself; with the player above it the two form a dock, and rows showing
// through the gaps between them would only be noise.
class Dock : public ui::View {
public:
    bool wantsTouch() const override { return true; }
    void draw(gfx::Canvas& c) override {
        c.fillRect(bounds(), gfx::kPaper);
        c.hline(0, 0, frame.w, gfx::Paint::tone(m::kHairlineTone));
    }
};

const char* const kRoutes[] = {"library", "radio"};  // by tab

class MusicScreen;
MusicScreen* gScreen = nullptr;  // for the console and the routes

class MusicScreen : public ui::TabScreen {
public:
    MusicScreen() {
        library_ = addTab(L("资料库", "Library"), &gfx::icon::music_note_list_20, std::make_unique<LibraryTab>());
        radio_ = addTab(L("电台", "Radio"), &gfx::icon::antenna_radiowaves_left_right_20, std::make_unique<RadioTab>());
        library_->onBarChanged = [this] {
            if (selectedScreen() == library_) syncBar();
        };
        add(&dock_);
        bringToFront(&tabBar());
        add(&mini_);
        mini_.onOpen = presentNowPlaying;
        sync();
        gScreen = this;
    }
    ~MusicScreen() override {
        if (gScreen == this) gScreen = nullptr;
    }

    void layout() override {
        ui::TabScreen::layout();
        const core::Rect bar = tabBar().frame;
        mini_.frame = {m::kScreenMargin, bar.y - kMiniGap - kMiniHeight, frame.w - 2 * m::kScreenMargin, kMiniHeight};
        int top = mini_.frame.y - kMiniGap;
        dock_.frame = {0, top, frame.w, frame.h - top};
    }

    void tick(uint32_t nowMs) override {
        ui::TabScreen::tick(nowMs);
        if (audio::version() != version_) sync();
    }

    void describe(sys::console::Fields& f) {
        static constexpr const char* kSource[] = {"none", "library", "radio"};
        static constexpr const char* kState[] = {"stopped", "loading", "playing", "paused"};
        static constexpr const char* kRepeat[] = {"off", "all", "one"};
        audio::NowPlaying now = audio::snapshot();
        f.text("music_tab", selectedScreen() == library_ ? "library" : "radio");
        f.flag("music_mini", !mini_.hidden);
        f.text("music_empty", library_->emptyKind());
        f.number("music_rows", static_cast<long long>(list().rowCount()));
        f.text("music_source", kSource[static_cast<int>(now.source)]);
        f.text("music_state", kState[static_cast<int>(now.state)]);
        f.number("music_index", now.index);
        f.text("music_title", now.title);
        f.text("music_status", statusLine(now));
        f.text("music_error", now.error);
        f.number("music_pos", now.positionMs);
        f.number("music_dur", now.durationMs);
        f.number("music_volume", audio::volume());
        f.text("music_repeat", kRepeat[static_cast<int>(now.repeat)]);
        f.flag("music_shuffle", now.shuffle);
        describeNowPlaying(f);
    }

    // `mrow INDEX`: scrolls that row of the list on screen clear of the floating
    // bars and answers with its centre.
    void rowCommand(const sys::console::Args& args, sys::console::Writer& out) {
        int index = -1;
        layoutIfNeeded();
        if (args.size() != 2 || !sys::console::parseInt(args[1], index) || index < 0 ||
            index >= static_cast<int>(list().rowCount())) {
            out.line("ERR usage: mrow INDEX (a row of the list on screen)");
            return;
        }
        ui::ListScreen* tab = static_cast<ui::ListScreen*>(selectedScreen());
        core::Rect row = list().rowFrame(static_cast<size_t>(index));
        tab->scroll().reveal(row.y - 8, row.h + 16 + clearance(), false);
        core::Point centre = list().toScreen({row.midX(), row.midY()});
        out.line("OK at " + std::to_string(centre.x) + " " + std::to_string(centre.y));
    }

private:
    LibraryTab* library_;
    RadioTab* radio_;
    Dock dock_;
    MiniPlayer mini_;
    uint32_t version_ = 0;

    ui::ListView& list() { return static_cast<ui::ListScreen*>(selectedScreen())->list(); }
    // Height the floating tab bar, or the whole dock, takes from a tab's content.
    int clearance() const { return m::kTabBarClearance + (mini_.hidden ? 0 : kMiniHeight + kMiniGap); }

    // The mini player is there whenever something is loaded, playing or not.
    void sync() {
        version_ = audio::version();
        audio::NowPlaying now = audio::snapshot();
        mini_.hidden = dock_.hidden = now.source == audio::Source::None;
        mini_.show(now);
        library_->setBottomClearance(clearance());
        radio_->setBottomClearance(clearance());
    }
};

void registerConsole() {
    static bool done = false;
    if (done) return;
    done = true;
    sys::console::addStateHook([](sys::console::Fields& f) {
        if (gScreen != nullptr) gScreen->describe(f);
    });
    sys::console::registerCommand("mrow", [](const sys::console::Args& args, sys::console::Writer& out) {
        if (gScreen != nullptr) gScreen->rowCommand(args, out);
        else out.line("ERR Music is not open");
    });
}

}  // namespace

std::unique_ptr<ui::Screen> makeRoot() {
    registerConsole();
    return std::make_unique<MusicScreen>();
}

void openRoute(ui::NavStack&, const char* route) {
    if (gScreen == nullptr) return;
    for (int tab = 0; tab < 2; ++tab) {
        if (std::strcmp(route, kRoutes[tab]) == 0) gScreen->select(tab);
    }
}

std::string route(const ui::NavStack&) {
    return gScreen != nullptr ? kRoutes[gScreen->selected()] : "";
}

}  // namespace app::music
