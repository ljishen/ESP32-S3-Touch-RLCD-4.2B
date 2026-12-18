// API level 3 (main/wasm/runtime.h): the canvas. The rules of its imports
// against the modules in tests/fixtures/wasm, and a canvas app on a navigation
// stack: frames on the beat, its drawing, its touches.
#include <stdlib.h>

#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

#include "core/l10n.h"
#include "gfx/canvas.h"
#include "platform/host/host.h"
#include "svc/appdata.h"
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
    CHECK(page.guardExit);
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
    CHECK_EQ(breaks(18), "frame_every takes 1 to " + std::to_string(wasm::kMaxFrameBeats) + " beats");
    CHECK_EQ(breaks(19), std::string());
    CHECK_EQ(breaks(6), std::string("unknown canvas flags"));
    CHECK_EQ(breaks(7), "radius over " + std::to_string(wasm::kMaxRadius));
    CHECK_EQ(breaks(8), std::string("sprite 3 is not set"));
    CHECK_EQ(breaks(9), "sprite id " + std::to_string(wasm::kMaxSprites) + " out of range");
    CHECK_EQ(breaks(10), "sprite size out of 1 to " + std::to_string(wasm::kMaxSpriteSize));
    CHECK_EQ(breaks(11), std::string("sprite bits not (w + 7) / 8 * h bytes"));
    CHECK_EQ(breaks(12), std::string("sprite 0 set again after it was drawn in this frame"));
    // 20 lines of 300 rows: 20 x (RLCD_DRAW_NS_CALL + 300 RLCD_DRAW_NS_LINE_ROW) over the budget, 19 under.
    static_assert(20 * (RLCD_DRAW_NS_CALL + 300 * RLCD_DRAW_NS_LINE_ROW) > wasm::kFrameDrawBudgetNs);
    static_assert(19 * (RLCD_DRAW_NS_CALL + 300 * RLCD_DRAW_NS_LINE_ROW) <= wasm::kFrameDrawBudgetNs);
    CHECK_EQ(breaks(13), "drawing of a frame over " + std::to_string(wasm::kFrameDrawBudgetNs / 1'000'000) + " ms");
    CHECK_EQ(breaks(14), std::string());
    // Off to the side, the lines are still counted by their rows; empty fills cost a call each.
    CHECK_EQ(breaks(15), "drawing of a frame over " + std::to_string(wasm::kFrameDrawBudgetNs / 1'000'000) + " ms");
    CHECK_EQ(breaks(16), std::string());
    // A sprite 1 pixel wide is counted by its rows (measured: 512 of 1 x 128 drew in 39 ms).
    static_assert(RLCD_MIN_DRAW_CALLS * (RLCD_DRAW_NS_CALL + 128 * (RLCD_DRAW_NS_SPRITE_ROW + RLCD_DRAW_NS_SPRITE_PIXEL)) >
                  wasm::kFrameDrawBudgetNs);
    CHECK_EQ(breaks(17), "drawing of a frame over " + std::to_string(wasm::kFrameDrawBudgetNs / 1'000'000) + " ms");
    std::string error;
    CHECK(wasm::App::load(bytes("canvas_without_frame.wasm"), error) == nullptr);
    CHECK_EQ(error, std::string("makes a canvas without rlcd_frame(i32, i32)"));
}

namespace {

// A fixture (canvas.wasm unless named) installed as example.canvas at api 3 on
// a temporary /data, on a stack, up to its first frame.
struct Rig {
    std::string root;
    uitest::Stage stage;
    ui::NavStack nav;
    ui::ModalHost modals;
    gfx::Canvas canvas{400, 300};

    // `overList`: the canvas screen is pushed over a list of the same app.
    explicit Rig(const std::string& wasm = "canvas.wasm", bool overList = false) {
        std::string pattern = (stdfs::temp_directory_path() / "wasm-level3-XXXXXX").string();
        root = mkdtemp(pattern.data());
        std::string dir = root + "/data/apps/example.canvas";
        stdfs::create_directories(dir);
        host::reset();
        host::setStorageRoot(root);
        svc::settings::begin();
        core::setLanguage(core::Language::English);
        stdfs::copy_file(here() + "/../fixtures/wasm/" + wasm, dir + "/app.wasm");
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
        if (overList) nav.push(std::make_unique<ui::ListScreen>("Under"), false);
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

TEST(wasm_level3_sprites_are_kept_and_drawn_by_id) {
    std::string error;
    std::unique_ptr<wasm::App> app = wasm::App::load(bytes("sprite.wasm"), error);
    CHECK_EQ(error, std::string());
    wasm::Page page;
    CHECK(app->build(0, page));
    wasm::Drawing drawing;
    CHECK(app->frame(0, 0, drawing));
    CHECK(drawing.ops[0].kind == wasm::DrawOp::Kind::Sprite);
    CHECK_EQ(drawing.ops[0].c, 0);
    wasm::App::Sprite outline = app->sprite(0);
    CHECK(outline.bits != nullptr);
    CHECK_EQ(int{outline.width}, 8);
    CHECK_EQ(int{outline.bits[1]}, 0x81);
    CHECK(app->sprite(1).bits == nullptr);
    // Set again, the sprite has a new version, so a frame drawing it differs.
    int32_t version = drawing.ops[0].d;
    CHECK(app->touch(0, static_cast<int32_t>(wasm::TouchPhase::Up), 0, 0));
    CHECK(app->frame(0, 31, drawing));
    CHECK(drawing.ops[0].d != version);
    CHECK_EQ(int{app->sprite(0).bits[1]}, 0xff);
}

TEST(wasm_level3_canvas_draws_sprites) {
    Rig rig("sprite.wasm");
    rig.draw();
    // The outline at (10, 10): its edge in ink, its inside left as it was.
    CHECK(rig.canvas.get(10, 10));
    CHECK(rig.canvas.get(17, 13));
    CHECK(!rig.canvas.get(13, 13));
    // At (-4, 290): its right half shows, its right edge at x 3.
    CHECK(rig.canvas.get(3, 293));
    CHECK(!rig.canvas.get(1, 293));
    // Set again filled at the same size, it is drawn as it is now even before
    // the next frame, and drawn anew though the frame's calls are the same.
    rig.stage.tap(200, 150);
    rig.draw();
    CHECK(rig.canvas.get(13, 13));
    rig.run(2 * sys::kFrameMs);
    rig.draw();
    CHECK(rig.canvas.get(13, 13));
    // Set larger, it is left out until a frame draws it: the last frame's
    // drawing was counted at the old size.
    rig.stage.tap(380, 280);
    rig.draw();
    CHECK(!rig.canvas.get(10, 10));
    rig.run(2 * sys::kFrameMs);
    rig.draw();
    CHECK(rig.canvas.get(20, 20));
}

TEST(wasm_level3_canvas_gets_the_last_move_before_a_frame) {
    Rig rig;
    rig.stage.finger.down(100, 100);
    rig.stage.finger.move(50, 0, 10);
    rig.stage.finger.up();
    rig.run(sys::kFrameMs);
    rig.stage.tap(380, 280);
    rig.run(600);
    // Down, one Move for the ten samples, Up, then the corner tap's Down and Up.
    CHECK_EQ(rig.seen("touches"), std::string("5"));
}

TEST(wasm_level3_a_touch_the_canvas_loses_ends_with_a_cancel) {
    Rig rig;
    rig.stage.finger.down(100, 100);
    // Something covers the canvas with the finger down: the rest of the touch
    // is not the app's, and when the canvas is back a Cancel ends it.
    rig.nav.push(std::make_unique<ui::ListScreen>("Cover"), false);
    rig.stage.finger.move(50, 0, 5);
    rig.stage.finger.up();
    rig.nav.pop(false);
    // Touched again before its first frame: the Cancel still comes first.
    rig.stage.tap(300, 200);
    rig.run(2 * sys::kFrameMs);
    // A touch that begins while the canvas slides in is not the app's at all.
    rig.nav.push(std::make_unique<ui::ListScreen>("Cover"), false);
    rig.nav.pop(true);
    rig.stage.tap(100, 100);
    rig.stage.settle();
    rig.run(2 * sys::kFrameMs);
    rig.stage.tap(380, 280);
    rig.run(600);
    // Down, Cancel; the tap's Down and Up; the corner tap's Down and Up.
    CHECK_EQ(rig.seen("phases"), std::string("030202"));
}

TEST(wasm_level3_canvas_draws_only_on_itself) {
    Rig rig("canvas.wasm", true);
    // Swiped halfway back, the canvas is at x 200: its fill from x -5000 must
    // stop at its own left edge, not run on over the list beside it.
    CHECK(rig.nav.beginBackSwipe());
    rig.nav.updateBackSwipe(200);
    rig.stage.layout();
    rig.draw();
    CHECK(rig.canvas.get(250, 295));
    CHECK(!rig.canvas.get(100, 295));
    rig.nav.endBackSwipe(0);
    rig.stage.settle();
}

TEST(wasm_level3_tells_the_time_in_the_users_zone) {
    const auto shown = [](const char* zone, int64_t now, const char* row) {
        Rig rig("clock.wasm");  // resets the host: the clock and the zone are set after it
        svc::settings::setString(svc::settings::key::kTimeZone, zone);
        host::setWallClock(now);
        rig.nav.top()->listScreen()->reload();
        return rig.seen(row);
    };
    const int64_t evening = 1796688000 + 13 * 3600 + 4 * 60 + 50;
    CHECK_EQ(shown("Asia/Shanghai", evening, "now"), std::string("2026-12-08 2 21:04:50 28800"));
    CHECK_EQ(shown("Asia/Shanghai", 0, "unset"), std::string("1970-01-01 4 08:00:00 28800"));
    CHECK_EQ(shown("Asia/Shanghai", 946684800, "now"), std::string("?"));  // 2000: the RTC was never set
    CHECK_EQ(shown("America/New_York", evening, "winter"), std::string("2026-12-07 1 19:00:00 -18000"));
    CHECK_EQ(shown("America/New_York", evening, "summer"), std::string("2026-07-08 3 08:00:00 -14400"));
    CHECK_EQ(shown("America/New_York", evening, "epoch"), std::string("1969-12-31 3 19:00:00 -18000"));
    CHECK_EQ(shown("Europe/London", evening, "leap day"), std::string("2000-02-29 2 00:00:00 0"));
    CHECK_EQ(shown("Europe/London", evening, "last"), std::string("9999-12-31 5 23:59:59 0"));
    CHECK_EQ(shown("Asia/Shanghai", evening, "never"), std::string("28800"));
}

TEST(wasm_level3_zone_lookups_are_counted_per_call) {
    std::string error;
    std::unique_ptr<wasm::App> app = wasm::App::load(bytes("clock.wasm"), error);
    CHECK(app != nullptr);
    CHECK(app->event(0, 1, wasm::kMaxZoneCalls));
    CHECK(app->event(0, 1, wasm::kMaxZoneCalls));  // counted anew
    CHECK(!app->event(0, 1, wasm::kMaxZoneCalls + 1));
    CHECK_EQ(app->error(), std::string("asks for the time zone more than 128 times in one call"));
}

// A frame may ask for rlcd_reload each time: the rebuild it asks for must not
// add a whole call's budget, or a whole call's saves, to every beat.
TEST(wasm_level3_canvas_rebuild_runs_on_a_frames_terms) {
    std::string error;
    std::unique_ptr<wasm::App> app = wasm::App::load(bytes("canvas_rebuild.wasm"), error);
    CHECK(app != nullptr);
    if (app == nullptr) return;
    int saves = 0;
    app->setServices({.save = [&](std::vector<uint8_t>) { return ++saves, true; }, .load = {}, .timer = {}, .banner = {}});
    wasm::Page page;
    CHECK_EQ(app->build(1, page), true);  // a first build has a whole call's budget
    CHECK_EQ(app->error(), std::string());
    CHECK_EQ(app->build(1, page, true), false);  // in a frame's place, a frame's budget
    CHECK_EQ(app->error(), std::string("instruction limit exceeded"));

    host::reset();
    app = wasm::App::load(bytes("canvas_rebuild.wasm"), error);
    CHECK(app != nullptr);
    if (app == nullptr) return;
    app->setServices({.save = [&](std::vector<uint8_t>) { return ++saves, true; }, .load = {}, .timer = {}, .banner = {}});
    saves = 0;
    CHECK(app->build(0, page) && app->build(0, page));
    CHECK_EQ(saves, 2);  // first builds save as often as they like
    CHECK(app->build(0, page, true) && app->build(0, page, true));
    CHECK_EQ(saves, 3);  // in a frame's place: one in RLCD_FRAME_SAVE_INTERVAL_MS
    host::advance(wasm::kFrameSaveIntervalMs);
    CHECK(app->build(0, page, true));
    CHECK_EQ(saves, 4);
}

TEST(wasm_level3_reload_from_a_frame_takes_the_next_frames_place) {
    Rig rig("canvas_rebuild.wasm");
    rig.run(2000);
    std::vector<uint8_t> data;
    CHECK(svc::appdata::load("example.canvas", data));
    int32_t builds = 0;
    if (data.size() == sizeof builds) std::memcpy(&builds, data.data(), sizeof builds);
    // The first build, then the first rebuild a frame asked for, in the next
    // frame's place; the next ones in the interval save nothing.
    CHECK_EQ(builds, 2);
    // Each rebuild takes the place of a frame: of the 64 beats in those 2 s
    // about half drew a frame, not all.
    rig.draw();
    int frames = 0;
    while (frames < 400 && rig.canvas.get(frames, 1)) ++frames;
    if (frames < 28 || frames > 36)
        test::fail(__FILE__, __LINE__, "frames drawn in 2 s of a reload each frame, expected 28 to 36: " + std::to_string(frames));
}
