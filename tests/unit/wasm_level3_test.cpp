// API level 3 (main/wasm/runtime.h): the canvas. The rules of its imports
// against the modules in tests/fixtures/wasm, and a canvas app on a navigation
// stack: frames on the beat, its drawing, its touches.
#include <stdlib.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

#include "core/l10n.h"
#include "gfx/canvas.h"
#include "platform/host/host.h"
#include "svc/settings.h"
#include "sys/runtime.h"
#include "sys/ui_loop.h"
#include "test.h"
#include "ui/controls/list_screen.h"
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

std::vector<uint8_t> bytes(const std::string& name) {
    std::ifstream file(here() + "/../fixtures/wasm/" + name, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), {}};
}

// Builds `screen` of canvas_bad.wasm and draws one frame of it: the error that
// stopped the app, "" when nothing did.
std::string breaks(int32_t screen) {
    std::string error;
    std::unique_ptr<wasm::App> app = wasm::App::load(bytes("canvas_bad.wasm"), error);
    CHECK(app != nullptr);
    wasm::Page page;
    wasm::Drawing drawing;
    if (app->build(screen, page)) app->frame(screen, 0, drawing);
    return app->error();
}

}  // namespace

TEST(wasm_level3_canvas_frames_record_their_drawing) {
    std::string error;
    std::unique_ptr<wasm::App> app = wasm::App::load(bytes("canvas.wasm"), error);
    CHECK_EQ(error, std::string());
    CHECK(app != nullptr);
    CHECK_EQ(app->importLevel(), 3);
    wasm::Page page;
    CHECK(app->build(0, page));
    CHECK(page.canvas);
    CHECK(page.sections.empty());
    wasm::Drawing drawing;
    const std::vector<wasm::DrawOp>& ops = drawing.ops;
    CHECK(app->frame(0, 0, drawing));
    CHECK_EQ(ops.size(), size_t{4});
    CHECK(ops[0].kind == wasm::DrawOp::Kind::Line);
    CHECK(ops[1].kind == wasm::DrawOp::Kind::Fill);
    CHECK_EQ(ops[1].a, 20);
    CHECK_EQ(ops[1].c, 10);
    CHECK(ops[1].ink);
    CHECK(ops[2].kind == wasm::DrawOp::Kind::Text);
    CHECK_EQ(drawing.text.substr(ops[2].textAt, ops[2].textLen), std::string("fast"));
    // Each frame starts a new list.
    CHECK(app->frame(0, 31, drawing));
    CHECK_EQ(ops.size(), size_t{4});
    CHECK(app->touch(0, static_cast<int32_t>(wasm::TouchPhase::Down), 100, 200));
    CHECK(app->frame(0, 31, drawing));
    CHECK_EQ(ops[1].a, 100);
    CHECK_EQ(ops[1].b, 200);
    CHECK_EQ(app->frameBeats(), 1);
    CHECK(app->touch(0, static_cast<int32_t>(wasm::TouchPhase::Up), 380, 20));
    CHECK_EQ(app->frameBeats(), 2);
}

TEST(wasm_level3_canvas_rules_stop_the_app) {
    CHECK_EQ(breaks(0), std::string());
    CHECK_EQ(breaks(1), std::string("drawing outside rlcd_frame"));
    CHECK_EQ(breaks(2), "more than " + std::to_string(wasm::kMaxDrawCalls) + " drawing calls in a frame");
    CHECK_EQ(breaks(3), std::string("unknown colour"));
    CHECK_EQ(breaks(4), std::string("unknown text size"));
    CHECK_EQ(breaks(5), "frame_every takes 1 to " + std::to_string(wasm::kMaxFrameBeats) + " beats");
    CHECK_EQ(breaks(6), std::string("unknown canvas flags"));
    CHECK_EQ(breaks(7), "radius over " + std::to_string(wasm::kMaxRadius));
    std::string error;
    CHECK(wasm::App::load(bytes("canvas_without_frame.wasm"), error) == nullptr);
    CHECK_EQ(error, std::string("makes a canvas without rlcd_frame(i32, i32)"));
}

namespace {

// canvas.wasm installed as example.canvas at api 3 on a temporary /data, on a stack.
struct Rig {
    std::string root;
    uitest::Stage stage;
    ui::NavStack nav;
    ui::ModalHost modals;
    gfx::Canvas canvas{400, 300};

    Rig() {
        std::string pattern = (stdfs::temp_directory_path() / "wasm-level3-XXXXXX").string();
        root = mkdtemp(pattern.data());
        std::string dir = root + "/data/apps/example.canvas";
        stdfs::create_directories(dir);
        host::reset();
        host::setStorageRoot(root);
        svc::settings::begin();
        core::setLanguage(core::Language::English);
        stdfs::copy_file(here() + "/../fixtures/wasm/canvas.wasm", dir + "/app.wasm");
        stdfs::copy_file(here() + "/../../sdk/examples/counter/icon.pbm", dir + "/icon.pbm");
        std::ofstream(dir + "/manifest.json")
            << R"({"id": "example.canvas", "version": "1.0.0", "api": 3, "name": {"en": "Canvas"}})";
        auto package = std::make_shared<wasm::Package>();
        std::string error;
        CHECK(wasm::readPackage("/data/apps/example.canvas", *package, error));
        CHECK_EQ(error, std::string());
        nav.frame = modals.frame = stage.root.bounds();
        nav.setInsets(20, 12);
        stage.root.add(&nav);
        stage.root.add(&modals);
        modals.makeCurrent();
        nav.push(wasm::makeRoot(package), false);
        // The app compiles on another thread, then its first frame comes on a
        // timer: up to that frame, whose line along the top shows.
        for (int ms = 0; ms < 1000 && !canvas.get(0, 0); ++ms) {
            run(1);
            draw();
        }
    }
    ~Rig() {
        modals.dismissAll();
        std::error_code ec;
        stdfs::remove_all(root, ec);
    }
    // Lets `ms` pass a millisecond at a time, so every frame comes on its beat.
    void run(uint32_t ms) {
        for (uint32_t t = 0; t < ms; ++t) {
            host::advance(1);
            sys::runPending();
        }
        stage.rest(0);
        stage.layout();
    }
    void draw() {
        canvas.clear();
        stage.root.render(canvas);
    }
    std::string seen(const std::string& title) {
        ui::ListScreen* list = nav.top() != nullptr ? nav.top()->listScreen() : nullptr;
        for (size_t i = 0; list != nullptr && i < list->list().rowCount(); ++i) {
            if (list->list().row(i).title == title) return list->list().row(i).value;
        }
        return "?";
    }
};

}  // namespace

TEST(wasm_level3_canvas_draws_on_the_beat_and_takes_touches) {
    Rig rig;
    rig.draw();
    // The whole screen is the app's: its line along the top row, no bar over it.
    CHECK(rig.canvas.get(0, 0));
    CHECK(rig.canvas.get(399, 0));
    CHECK(rig.canvas.get(25, 25));
    CHECK(!rig.canvas.get(35, 25));
    // A fill from x -5000, 5100 wide: what shows ends at x 99, as the app meant.
    CHECK(rig.canvas.get(99, 295));
    CHECK(!rig.canvas.get(100, 295));
    rig.run(10 * sys::kFrameMs);
    rig.stage.finger.down(200, 150);
    rig.run(sys::kFrameMs);
    rig.draw();
    CHECK(rig.canvas.get(205, 155));
    CHECK(!rig.canvas.get(25, 25));
    rig.stage.finger.up();
    // Every 2 beats from here.
    rig.stage.tap(380, 20);
    rig.run(10 * sys::kFrameMs);
    rig.stage.tap(380, 280);
    rig.run(600);
    // The first, one a beat for the 11 beats to the corner tap, then one every
    // 2 beats for the 10 after it.
    CHECK_EQ(rig.seen("frames"), std::to_string(1 + 11 + 5));
    CHECK_EQ(rig.seen("last ms"), std::to_string(2 * sys::kFrameMs));
    CHECK_EQ(rig.seen("touches"), std::string("6"));
    CHECK_EQ(rig.seen("phase"), std::to_string(static_cast<int>(wasm::TouchPhase::Up)));
    // Covered by the screen it pushed, it has no frames.
    rig.run(10 * sys::kFrameMs);
    rig.nav.top()->listScreen()->reload();
    CHECK_EQ(rig.seen("frames"), std::to_string(1 + 11 + 5));
    // Nor while a back swipe shows it: a frame that pushed then would end the swipe.
    CHECK(rig.nav.beginBackSwipe());
    rig.nav.updateBackSwipe(100);
    rig.run(10 * sys::kFrameMs);
    rig.nav.endBackSwipe(0);
    rig.stage.settle();
    rig.run(sys::kFrameMs);
    rig.nav.top()->listScreen()->reload();
    CHECK_EQ(rig.seen("frames"), std::to_string(1 + 11 + 5));
    // Back on display once the slide is over, it draws again: the frames due
    // during the slide wait for its end.
    rig.nav.pop(true);
    rig.run(2 * sys::kFrameMs);
    rig.stage.settle();
    rig.run(10 * sys::kFrameMs);
    rig.draw();
    CHECK(rig.canvas.get(0, 0));
    rig.stage.tap(380, 280);
    rig.run(600);
    CHECK(rig.seen("frames") != std::to_string(1 + 11 + 5));
}
