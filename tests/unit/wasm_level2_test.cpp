// API level 2 (main/wasm/runtime.h): the rules of the new imports against the
// modules in tests/fixtures/wasm, and the Notes example in sdk/examples driven
// on a navigation stack with its questions, timer, saved data and route.
#include <stdlib.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

#include "core/l10n.h"
#include "gfx/icons.h"
#include "hal/storage.h"
#include "platform/host/host.h"
#include "svc/appdata.h"
#include "svc/notify.h"
#include "svc/settings.h"
#include "sys/app.h"
#include "sys/runtime.h"
#include "test.h"
#include "ui/controls/alert.h"
#include "ui/controls/list_screen.h"
#include "ui/metrics.h"
#include "ui/nav_stack.h"
#include "ui/sheet.h"
#include "ui_controls_test_util.h"
#include "wasm/package.h"
#include "wasm/runtime.h"
#include "wasm/screen.h"

namespace {

namespace stdfs = std::filesystem;

std::string here() {
    std::string file = __FILE__;
    return file.substr(0, file.rfind('/'));
}

std::vector<uint8_t> bytes(const std::string& path) {
    std::ifstream file(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), {}};
}

std::unique_ptr<wasm::App> fixture(const std::string& name, std::string& error) {
    return wasm::App::load(bytes(here() + "/../fixtures/wasm/" + name), error);
}

const std::string kNotes = here() + "/../../sdk/examples/notes";

// The Notes app installed on a temporary /data, on a stack with modals.
struct Rig {
    std::string root;
    uitest::Stage stage;
    ui::NavStack nav;
    ui::ModalHost modals;
    std::shared_ptr<const wasm::Package> package;

    // The Notes example, or a fixture module installed as example.fixture at api 2.
    explicit Rig(const std::string& module = {}) {
        std::string pattern = (stdfs::temp_directory_path() / "wasm-level2-XXXXXX").string();
        root = mkdtemp(pattern.data());
        stdfs::create_directories(root + "/data/apps");
        host::reset();
        host::setStorageRoot(root);
        svc::settings::begin();
        core::setLanguage(core::Language::English);
        std::string id = module.empty() ? "example.notes" : "example.fixture";
        stdfs::copy(kNotes, root + "/data/apps/" + id, stdfs::copy_options::recursive);
        if (!module.empty()) {
            stdfs::copy_file(here() + "/../fixtures/wasm/" + module, root + "/data/apps/" + id + "/app.wasm",
                             stdfs::copy_options::overwrite_existing);
            std::ofstream(root + "/data/apps/" + id + "/manifest.json")
                << R"({"id": "example.fixture", "version": "1.0.0", "api": 2, "name": {"en": "Fixture"}})";
        }
        auto read = std::make_shared<wasm::Package>();
        std::string error;
        CHECK(wasm::readPackage("/data/apps/" + id, *read, error));
        CHECK_EQ(error, std::string());
        package = read;
        nav.frame = modals.frame = stage.root.bounds();
        nav.setInsets(20, 12);
        stage.root.add(&nav);
        stage.root.add(&modals);
        modals.makeCurrent();
    }
    ~Rig() {
        modals.dismissAll();
        std::error_code ec;
        stdfs::remove_all(root, ec);
    }
    void open() {
        nav.push(wasm::makeRoot(package), false);
        run(600);
    }
    void run(uint32_t ms) {
        for (uint32_t t = 0; t < ms; t += 20) {
            stage.rest(20);
            sys::runPending();
        }
    }
    ui::ListScreen* page() { return nav.top() != nullptr ? nav.top()->listScreen() : nullptr; }
    int find(const std::string& title) {
        for (size_t i = 0; page() != nullptr && i < page()->list().rowCount(); ++i) {
            if (page()->list().row(i).title == title) return static_cast<int>(i);
        }
        return -1;
    }
    const ui::Row* row(const std::string& title) {
        int index = find(title);
        return index < 0 ? nullptr : &page()->list().row(static_cast<size_t>(index));
    }
    bool tap(const std::string& title) {
        int index = find(title);
        if (index < 0) return false;
        core::Rect frame = page()->list().rowFrame(static_cast<size_t>(index));
        page()->scroll().reveal(frame.y, frame.h, false);
        stage.layout();
        stage.tap(page()->list().toScreen({frame.midX(), frame.midY()}));
        run(600);
        return true;
    }
    // Types on the text entry's keyboard (q w e r t y ... by column), then return.
    void type(std::initializer_list<int> columns) {
        int top = 300 - ui::metrics::kKeyboardHeight + ui::metrics::kKeyboardTopPadding;
        for (int column : columns) {
            stage.tap({20 + 40 * column, top + 19});
            run(100);
        }
        stage.tap({350, top + 3 * 44 + 19});
        run(600);
    }
    void tapModal(core::Rect r) {
        stage.layout();
        stage.tap(uitest::centre(r));
        run(600);
    }
};

}  // namespace

TEST(wasm_level2_exports_follow_the_imports) {
    std::string error;
    CHECK(fixture("ask_without_answer.wasm", error) == nullptr);
    CHECK_EQ(error, std::string("asks questions without rlcd_answer(i32, i32)"));
    CHECK(fixture("timer_without_export.wasm", error) == nullptr);
    CHECK_EQ(error, std::string("sets a timer without rlcd_timer()"));
}

TEST(wasm_level2_questions_and_navigation_keep_their_places) {
    std::string error;
    auto app = fixture("ask_in_build.wasm", error);
    CHECK(app != nullptr);
    wasm::Page page;
    CHECK(app != nullptr && !app->build(0, page));
    CHECK(app != nullptr && app->error() == "question inside rlcd_build or rlcd_visible");

    app = fixture("menu_bad.wasm", error);
    CHECK(app != nullptr && !app->event(0, 1, 0));
    CHECK(app != nullptr && app->error() == "a menu has 1 to 4 options, none empty");

    app = fixture("nav_in_visible.wasm", error);
    CHECK(app != nullptr && !app->visible(0, true));
    CHECK(app != nullptr && app->error() == "navigation inside rlcd_visible");
}

TEST(wasm_level2_notes_asks_saves_and_answers) {
    Rig rig;
    rig.open();
    CHECK(rig.tap("New Note"));
    CHECK_EQ(rig.modals.count(), 1u);
    rig.type({0, 1, 2});  // q w e
    CHECK_EQ(rig.modals.count(), 0u);
    const ui::Row* note = rig.row("qwe");
    CHECK(note != nullptr);
    CHECK(note != nullptr && note->icon == &gfx::icon::info_circle_fill_20 && note->subtitle == "1");

    // Saved: written on a worker, inline here, and read back from the files.
    std::vector<uint8_t> saved;
    CHECK(svc::appdata::load("example.notes", saved));
    CHECK(saved.size() == 5 && saved[0] == 1 && saved[1] == 3);
    CHECK(stdfs::exists(rig.root + "/data/appdata/example.notes/save-a"));

    // A note's menu, then Delete, which asks first; Cancel keeps it.
    CHECK(rig.tap("qwe"));
    auto* sheet = static_cast<ui::ActionSheet*>(rig.modals.top());
    CHECK(sheet != nullptr);
    if (sheet == nullptr) return;
    rig.tapModal(sheet->optionRect(1));
    auto* alert = static_cast<ui::Alert*>(rig.modals.top());
    CHECK(alert != nullptr);
    if (alert == nullptr) return;
    rig.tapModal(alert->buttonRect(0));
    CHECK(rig.row("qwe") != nullptr);
    CHECK(rig.tap("qwe"));
    sheet = static_cast<ui::ActionSheet*>(rig.modals.top());
    if (sheet == nullptr) return;
    rig.tapModal(sheet->optionRect(1));
    alert = static_cast<ui::Alert*>(rig.modals.top());
    if (alert == nullptr) return;
    rig.tapModal(alert->buttonRect(1));
    CHECK(rig.row("qwe") == nullptr);
    CHECK(svc::appdata::load("example.notes", saved) && saved.size() == 1 && saved[0] == 0);
}

TEST(wasm_level2_banner_names_the_app) {
    const auto bannerOf = [](const std::string& module) {
        Rig rig(module);
        svc::notify::begin();
        rig.open();
        CHECK(rig.tap("New Note"));
        rig.type({0});
        svc::notify::Banner banner;
        CHECK(svc::notify::popBanner(banner));
        return banner.title;
    };
    CHECK_EQ(bannerOf(""), std::string("Notes"));  // the app's own title is its name: once is enough
    CHECK_EQ(bannerOf("../../../sdk/examples/notes/app.wasm"), std::string("Fixture · Notes"));
}

TEST(wasm_level2_leaving_answers_cancel) {
    Rig rig;
    rig.open();
    CHECK(rig.tap("New Note"));
    CHECK_EQ(rig.modals.count(), 1u);
    rig.modals.dismissAll();  // as the shell does when the user goes Home
    rig.run(600);
    CHECK_EQ(rig.modals.count(), 0u);
    // The question was answered -1, so another can be asked.
    CHECK(rig.tap("New Note"));
    CHECK_EQ(rig.modals.count(), 1u);
}

TEST(wasm_level2_timer_runs_while_shown) {
    Rig rig;
    rig.open();
    CHECK(rig.tap("About"));
    auto open = [&] { return rig.row("Open for") != nullptr ? rig.row("Open for")->value : std::string("none"); };
    CHECK_EQ(open(), std::string("0"));
    host::advance(1000);
    rig.run(100);
    CHECK_EQ(open(), std::string("1"));
    // Back on the root, About's rlcd_visible(1, 0) has cancelled the timer.
    rig.nav.pop(false);
    rig.run(100);
    host::advance(3000);
    rig.run(100);
    CHECK(rig.tap("About"));
    CHECK_EQ(open(), std::string("0"));
}

TEST(wasm_level2_route_opens_its_screen) {
    Rig rig;
    rig.open();
    CHECK_EQ(rig.package->routes.size(), size_t{1});
    wasm::openRoute(rig.nav, "about");
    rig.run(600);
    CHECK_EQ(rig.nav.depth(), size_t{2});
    CHECK(rig.row("Notes") != nullptr && rig.row("Notes")->subtitle == "An example app");
    wasm::openRoute(rig.nav, "nowhere");  // unknown: left as it is
    CHECK_EQ(rig.nav.depth(), size_t{2});
}

TEST(appdata_keeps_the_newer_whole_file) {
    std::string pattern = (stdfs::temp_directory_path() / "appdata-XXXXXX").string();
    std::string root = mkdtemp(pattern.data());
    host::reset();
    host::setStorageRoot(root);
    std::vector<uint8_t> out;
    CHECK(!svc::appdata::load("a.b", out));
    CHECK(svc::appdata::save("a.b", {1, 2, 3}, svc::appdata::open("a.b")));
    CHECK(svc::appdata::save("a.b", {4, 5}, svc::appdata::open("a.b")));
    CHECK(svc::appdata::load("a.b", out) && out == std::vector<uint8_t>({4, 5}));
    // The newer file cut short: the older one is read.
    std::string dir = root + "/data/appdata/a.b";
    std::string newer = stdfs::file_size(dir + "/save-b") == 18 ? dir + "/save-b" : dir + "/save-a";
    stdfs::resize_file(newer, 17);
    CHECK(svc::appdata::load("a.b", out) && out == std::vector<uint8_t>({1, 2, 3}));
    // The next save goes over the broken one.
    CHECK(svc::appdata::save("a.b", {6}, svc::appdata::open("a.b")));
    CHECK(svc::appdata::load("a.b", out) && out == std::vector<uint8_t>({6}));

    // A save not yet written is dropped by erase, and never lands afterwards.
    host::holdWorkers(true);
    CHECK(svc::appdata::save("a.b", {7}, svc::appdata::open("a.b")));
    CHECK(svc::appdata::load("a.b", out) && out == std::vector<uint8_t>({7}));
    uint32_t before = svc::appdata::open("a.b");
    svc::appdata::erase("a.b");
    CHECK(!svc::appdata::load("a.b", out));
    // An app still running from before saves nothing more.
    CHECK(!svc::appdata::save("a.b", {8}, before));
    while (host::heldWorkers() > 0) host::runHeldWorker();
    host::holdWorkers(false);
    CHECK(!svc::appdata::load("a.b", out));
    CHECK(!stdfs::exists(dir));
    std::error_code ec;
    stdfs::remove_all(root, ec);
}

TEST(appdata_refuses_a_save_that_has_no_room) {
    std::string pattern = (stdfs::temp_directory_path() / "appdata-XXXXXX").string();
    std::string root = mkdtemp(pattern.data());
    host::reset();
    host::setStorageRoot(root);
    stdfs::create_directories(root + "/data");
    const uint32_t epoch = svc::appdata::open("a.b");
    auto leave = [&](uint64_t bytes) {  // of the 2 MB the host gives /data
        stdfs::remove(root + "/data/full");
        hal::fs::Space space{};
        CHECK(hal::fs::space("/data", space));
        std::ofstream(root + "/data/full").close();
        stdfs::resize_file(root + "/data/full", space.freeBytes - bytes);
        svc::appdata::open("a.b");  // measures again
    };
    std::vector<uint8_t> out;
    leave(8192);  // a file and its directories take three clusters
    CHECK(!svc::appdata::save("a.b", {1}, epoch));
    CHECK(!svc::appdata::load("a.b", out));
    leave(12288);
    CHECK(svc::appdata::save("a.b", {1}, epoch));
    leave(0);
    CHECK(!svc::appdata::save("a.b", {2}, epoch));  // the second file needs a cluster of its own
    CHECK(svc::appdata::load("a.b", out) && out == std::vector<uint8_t>({1}));
    leave(4096);
    CHECK(svc::appdata::save("a.b", {3}, epoch));
    leave(0);
    CHECK(svc::appdata::save("a.b", {4}, epoch));  // over the older file
    CHECK(!svc::appdata::save("a.b", std::vector<uint8_t>(5000), epoch));
    CHECK(svc::appdata::load("a.b", out) && out == std::vector<uint8_t>({4}));
    std::error_code ec;
    stdfs::remove_all(root, ec);
}

TEST(wasm_level2_imports_set_the_level_a_manifest_needs) {
    std::string error;
    auto notes = wasm::App::compile(bytes(kNotes + "/app.wasm"), error);
    auto counter = wasm::App::compile(bytes(here() + "/../../sdk/examples/counter/app.wasm"), error);
    CHECK(notes != nullptr && notes->importLevel() == 2);
    CHECK(counter != nullptr && counter->importLevel() == 1);
}

// Each save and load copies the data: a loop of them must not hold the UI thread for its budget.
TEST(wasm_level2_saves_and_loads_are_bounded) {
    int reads = 0;
    for (int id : {1, 2}) {
        std::string error;
        auto app = fixture("storage.wasm", error);
        CHECK_EQ(error, std::string(""));
        if (app == nullptr) return;
        app->setServices({.save = [](std::vector<uint8_t>) { return true; },
                          .load = [&](std::vector<uint8_t>& out) {
                              ++reads;
                              out = {1, 2, 3};
                              return true;
                          },
                          .timer = {},
                          .banner = {}});
        CHECK(app->event(0, id, wasm::kMaxStorageCalls));
        CHECK(app->event(0, id, wasm::kMaxStorageCalls));  // counted per call
        CHECK(!app->event(0, id, wasm::kMaxStorageCalls + 1));
        CHECK_EQ(app->error(), std::string("more than 64 saves and loads in one call"));
    }
    CHECK_EQ(reads, 1);  // the flash is read once
}

TEST(wasm_level2_reload_asked_for_often_is_one) {
    std::string error;
    auto app = fixture("storage.wasm", error);
    CHECK(app != nullptr && app->event(0, 3, 100));
    if (app != nullptr) CHECK_EQ(app->takeRequests().size(), size_t{1});
}

TEST(wasm_level2_input_text_is_cut_to_its_bytes) {
    Rig rig("answers.wasm");
    rig.open();
    CHECK(rig.tap("Type"));
    CHECK_EQ(rig.modals.count(), 1u);
    rig.type({});  // return at once: the initial text, cut to 4 bytes on a character
    CHECK(rig.row("Ask") != nullptr && rig.row("Ask")->value == "3");
}

TEST(wasm_level2_answer_while_away_does_not_move_the_app) {
    Rig rig("answers.wasm");
    rig.open();
    CHECK(rig.tap("Ask"));
    CHECK_EQ(rig.modals.count(), 1u);
    // The shell leaves the app: the screen goes, then the question is dismissed.
    rig.nav.top()->onDisappear();
    rig.modals.dismissAll();
    rig.run(600);
    CHECK_EQ(rig.modals.count(), 0u);  // asked again: held until the app is back
    CHECK_EQ(rig.nav.depth(), size_t{1});  // and its push dropped
    rig.nav.top()->onAppear();
    rig.run(600);
    CHECK_EQ(rig.modals.count(), 1u);
}

// NavStack::pop calls the screen's onAppear before it starts its transition. A
// timer that came due while the app was away is called after, not from there:
// its push is a whole push, and the screen under it is hidden once it ends.
TEST(wasm_level2_timer_due_on_return_navigates_after_the_pop) {
    Rig rig("timer_nav.wasm");
    rig.open();
    ui::Screen* root = rig.nav.top();
    CHECK(rig.tap("Arm"));
    CHECK_EQ(rig.nav.depth(), size_t{2});
    rig.nav.top()->onDisappear();  // the app goes away; its timer comes due
    host::advance(1500);
    rig.run(100);
    CHECK_EQ(rig.nav.depth(), size_t{2});
    rig.nav.pop(false);  // back on the root, as a route to it would
    CHECK_EQ(rig.nav.depth(), size_t{1});
    rig.run(600);
    CHECK_EQ(rig.nav.depth(), size_t{2});
    CHECK(rig.nav.top() != root);
    CHECK(!rig.nav.transitioning());
    CHECK(root->hidden);
}

// A timer due during a back swipe waits for the swipe to end: a push would
// take the swipe as given up.
TEST(wasm_level2_timer_waits_for_a_back_swipe) {
    Rig rig("timer_nav.wasm");
    rig.open();
    CHECK(rig.tap("Arm"));
    host::advance(1500);
    rig.run(600);  // the timer from Arm pushed screen 1 again
    CHECK_EQ(rig.nav.depth(), size_t{3});
    CHECK(rig.tap("Again"));
    CHECK(rig.nav.beginBackSwipe());
    rig.nav.updateBackSwipe(100);
    host::advance(1500);
    rig.run(100);
    CHECK_EQ(rig.nav.depth(), size_t{2});  // still the swipe's pop: nothing pushed
    CHECK(rig.nav.transitioning());
    rig.nav.endBackSwipe(2000);  // a flick: the pop goes through
    rig.run(600);
    CHECK_EQ(rig.nav.depth(), size_t{3});  // then the timer's push
    CHECK(!rig.nav.transitioning());
}
