#include <memory>
#include <string>

#include "test.h"
#include "ui/motion.h"
#include "ui/nav_stack.h"
#include "ui/scroll_view.h"
#include "ui/sheet.h"
#include "ui_test_util.h"

namespace {

using uitest::run;
using uitest::settle;

std::string gLog;      // appear / disappear / destroy events, e.g. "+A -A +B ~B"
int gAlive = 0;

struct Page : ui::Screen {
    bool refuseBack = false;
    explicit Page(const char* name) {
        title = name;
        ++gAlive;
    }
    ~Page() override {
        --gAlive;
        gLog += "~" + title + " ";
    }
    void onAppear() override { gLog += "+" + title + " "; }
    void onDisappear() override { gLog += "-" + title + " "; }
    bool onBack() override { return refuseBack; }
};

struct Stack {
    ui::View root{core::Rect{0, 0, 400, 300}};
    ui::NavStack nav;
    ui::TouchDispatcher dispatcher{&root};
    uitest::Finger finger{dispatcher};

    Stack() {
        gLog.clear();
        nav.frame = root.bounds();
        root.add(&nav);
        nav.push(std::make_unique<Page>("A"), false);
        root.layoutIfNeeded();
    }
    // The stack destroys popped screens on its next tick, as the UI loop does each frame.
    void frames(uint32_t ms) {
        for (uint32_t t = 0; t < ms; t += 20) {
            run(20);
            root.tickTree(hal::millis());
        }
    }
};

}  // namespace

TEST(ui_nav_push_slides_in_with_parallax) {
    Stack s;
    Page* a = static_cast<Page*>(s.nav.top());
    Page* b = s.nav.push(std::make_unique<Page>("B"));
    CHECK_EQ(s.nav.depth(), size_t{2});
    CHECK(s.nav.top() == b);
    CHECK(s.nav.transitioning());
    CHECK_EQ(b->frame.x, 400);
    CHECK_EQ(gLog, std::string("+A -A +B "));
    s.frames(160);
    CHECK(b->frame.x > 0 && b->frame.x < 200);  // ease-out: past half way at half time
    // The outgoing screen moves a third as far, the other way.
    CHECK(std::abs(a->frame.x * 3 + (400 - b->frame.x)) <= 3);
    CHECK(!a->hidden);
    s.frames(200);
    CHECK(!s.nav.transitioning());
    CHECK_EQ(b->frame.x, 0);
    CHECK(a->hidden);
    CHECK_EQ(a->frame.x, 0);
    CHECK(b->nav() == &s.nav);
    CHECK(b->contentRect() == (core::Rect{0, 56, 400, 244}));
}

TEST(ui_nav_pop_and_back) {
    Stack s;
    int before = gAlive;
    s.nav.push(std::make_unique<Page>("B"), false);
    s.nav.push(std::make_unique<Page>("C"), false);
    gLog.clear();
    CHECK(s.nav.back());
    CHECK_EQ(s.nav.depth(), size_t{2});  // logical state changes at once
    CHECK_EQ(s.nav.top()->title, std::string("B"));
    CHECK_EQ(gLog, std::string("-C +B "));
    CHECK_EQ(gAlive, before + 2);  // C lives until it has slid away
    s.frames(400);
    CHECK_EQ(gAlive, before + 1);
    CHECK_EQ(gLog, std::string("-C +B ~C "));

    static_cast<Page*>(s.nav.top())->refuseBack = true;
    CHECK(s.nav.back());  // the screen handled it
    CHECK_EQ(s.nav.depth(), size_t{2});
    static_cast<Page*>(s.nav.top())->refuseBack = false;
    s.nav.pop(false);
    s.frames(20);
    CHECK_EQ(s.nav.depth(), size_t{1});
    CHECK(!s.nav.back());  // nothing to go back to: the shell's turn
    s.nav.pop();
    CHECK_EQ(s.nav.depth(), size_t{1});
    CHECK(!s.nav.top()->hidden);
}

TEST(ui_nav_pop_to_root_and_interrupted_transitions) {
    Stack s;
    int before = gAlive;
    s.nav.push(std::make_unique<Page>("B"));
    s.nav.push(std::make_unique<Page>("C"));  // interrupts B's push: it completes at once
    CHECK_EQ(s.nav.depth(), size_t{3});
    s.frames(100);
    s.nav.push(std::make_unique<Page>("D"));
    s.frames(60);
    s.nav.popToRoot();
    CHECK_EQ(s.nav.depth(), size_t{1});
    CHECK_EQ(s.nav.top()->title, std::string("A"));
    s.frames(400);
    CHECK_EQ(gAlive, before);
    CHECK(!s.nav.transitioning());
    CHECK(!s.nav.top()->hidden);
    CHECK_EQ(s.nav.top()->frame.x, 0);
}

TEST(ui_nav_back_swipe_cancel_restores_the_screen) {
    Stack s;
    Page* b = s.nav.push(std::make_unique<Page>("B"), false);
    Page* a = static_cast<Page*>(s.nav.rootScreen());
    gLog.clear();
    CHECK(s.nav.beginBackSwipe());
    s.nav.updateBackSwipe(100);
    CHECK_EQ(b->frame.x, 100);
    CHECK(!a->hidden);
    CHECK(a->frame.x < 0);
    s.nav.endBackSwipe(0);  // released before half way, without a flick
    s.frames(400);
    CHECK(!s.nav.transitioning());
    CHECK_EQ(s.nav.depth(), size_t{2});
    CHECK(s.nav.top() == b);
    CHECK_EQ(b->frame.x, 0);
    CHECK(a->hidden);
    CHECK_EQ(gLog, std::string("-B +A -A +B "));  // appear/disappear stay paired

    // A flick back to the left cancels even from past half way.
    CHECK(s.nav.beginBackSwipe());
    s.nav.updateBackSwipe(300);
    s.nav.endBackSwipe(-800);
    s.frames(400);
    CHECK_EQ(s.nav.depth(), size_t{2});
}

TEST(ui_nav_back_swipe_completes_by_distance_or_velocity) {
    Stack s;
    int before = gAlive;
    s.nav.push(std::make_unique<Page>("B"), false);
    s.nav.push(std::make_unique<Page>("C"), false);
    CHECK(s.nav.beginBackSwipe());
    s.nav.updateBackSwipe(250);  // past half way
    s.nav.endBackSwipe(0);
    s.frames(400);
    CHECK_EQ(s.nav.depth(), size_t{2});
    CHECK_EQ(gAlive, before + 1);

    CHECK(s.nav.beginBackSwipe());
    s.nav.updateBackSwipe(40);  // barely moved, but flicked
    s.nav.endBackSwipe(900);
    s.frames(400);
    CHECK_EQ(s.nav.depth(), size_t{1});
    CHECK(!s.nav.transitioning());
    CHECK(!s.nav.beginBackSwipe());  // at the root there is nothing to swipe to
}

TEST(ui_nav_back_swipe_goes_on_at_the_fingers_pace) {
    Stack s;
    s.nav.push(std::make_unique<Page>("B"), false);
    s.nav.push(std::make_unique<Page>("C"), false);
    CHECK(s.nav.beginBackSwipe());
    s.nav.updateBackSwipe(200);  // half way: 200 px left
    s.nav.endBackSwipe(6000);    // 100 ms at 6000 px/s, raised to the least, 120 ms
    s.frames(80);
    CHECK(s.nav.transitioning());
    s.frames(40);
    CHECK(!s.nav.transitioning());

    s.nav.push(std::make_unique<Page>("C"), false);
    CHECK(s.nav.beginBackSwipe());
    s.nav.updateBackSwipe(200);
    s.nav.endBackSwipe(0);  // let go: the rest of the push's time, 160 ms
    s.frames(140);
    CHECK(s.nav.transitioning());
    s.frames(40);
    CHECK(!s.nav.transitioning());
}

TEST(ui_nav_back_button_and_bar_items) {
    Stack s;
    Page* b = s.nav.push(std::make_unique<Page>("B"), false);
    int fired = 0;
    b->rightItems.push_back({nullptr, "Edit", [&] { ++fired; }, true});
    s.root.layoutIfNeeded();
    s.finger.down(380, 38);  // right item, bar spans y 20..56
    CHECK(s.dispatcher.target() == &s.nav);
    s.finger.up();
    CHECK_EQ(fired, 1);
    s.finger.down(380, 38);  // sliding off lets go
    s.finger.move(-120, 60, 4);
    s.finger.up();
    CHECK_EQ(fired, 1);
    s.finger.down(24, 38);  // back button: 28 px circle at x = 10
    s.finger.up();
    CHECK_EQ(s.nav.depth(), size_t{1});
    s.frames(400);
    s.finger.down(24, 38);  // the root has no back button
    CHECK(s.dispatcher.target() != &s.nav);
    s.finger.up();
}

TEST(ui_nav_large_title_collapses_with_scroll) {
    struct Scrolling : Page {
        ui::ScrollView scroll;
        Scrolling() : Page("S") {
            largeTitle = true;
            add(&scroll);
        }
        void layout() override {
            scroll.frame = contentRect();
            setNavScroll(&scroll);
            scroll.setContentLength(1000);
        }
    };
    Stack s;
    auto* page = s.nav.push(std::make_unique<Scrolling>(), false);
    s.root.layoutIfNeeded();
    CHECK_EQ(page->largeTitleInset(), ui::metrics::kLargeTitleHeight);
    CHECK_EQ(page->scroll.leadingInset(), ui::metrics::kLargeTitleHeight);
    CHECK_EQ(page->scrollOffset(), 0);
    page->scroll.scrollTo(120);
    CHECK_EQ(page->scrollOffset(), 120);
    // Drawing through the collapse must work at every stage of the bar title's rise.
    gfx::Canvas canvas(400, 300);
    for (int i = 0; i < 12; ++i) {
        s.frames(20);
        s.root.render(canvas);
    }
    CHECK(!ui::animator::active());
}

TEST(ui_sheet_present_drag_and_dismiss) {
    ui::View root{core::Rect{0, 0, 400, 300}};
    ui::ModalHost host;
    host.frame = root.bounds();
    root.add(&host);
    ui::TouchDispatcher dispatcher{&root};
    uitest::Finger finger{dispatcher};
    auto frames = [&](uint32_t ms) {
        for (uint32_t t = 0; t < ms; t += 20) {
            run(20);
            root.tickTree(hal::millis());
            root.layoutIfNeeded();
        }
    };
    CHECK(host.hitTest({200, 150}) == nullptr);  // empty: transparent to touches
    CHECK(!host.dismissTop());

    int dismissed = 0;
    ui::Sheet* sheet = host.presentSheet(std::make_unique<ui::View>(), 200);
    sheet->onDismiss = [&] { ++dismissed; };
    CHECK_EQ(host.count(), size_t{1});
    frames(800);
    CHECK(!ui::animator::active());
    CHECK(sheet->contentView()->frame == (core::Rect{0, 116, 400, 184}));
    CHECK(host.hitTest({200, 20}) == sheet);  // the backdrop swallows touches

    // A short drag springs back.
    finger.down(200, 105);
    finger.move(0, 40, 8);
    frames(20);
    CHECK_EQ(sheet->contentView()->frame.y, 156);
    finger.rest(150);
    finger.up();
    frames(800);
    CHECK_EQ(host.count(), size_t{1});
    CHECK_EQ(sheet->contentView()->frame.y, 116);

    // Past 30 % of its height it goes.
    finger.down(200, 105);
    finger.move(0, 80, 16);
    finger.rest(150);
    finger.up();
    CHECK(sheet->dismissing());
    frames(800);
    CHECK_EQ(host.count(), size_t{0});
    CHECK_EQ(dismissed, 1);

    // A flick dismisses from anywhere; so does a tap on the backdrop.
    sheet = host.presentSheet(std::make_unique<ui::View>(), 200);
    frames(800);
    finger.down(200, 105);
    finger.move(0, 30, 3);  // 1000 px/s
    finger.up();
    frames(800);
    CHECK_EQ(host.count(), size_t{0});

    ui::Sheet* lower = host.presentSheet(std::make_unique<ui::View>(), 200);
    ui::Sheet* upper = host.presentSheet(std::make_unique<ui::View>(), 120);
    frames(800);
    CHECK(host.top() == upper);
    finger.down(200, 30);
    finger.up();
    CHECK(upper->dismissing());
    CHECK(!lower->dismissing());  // only the top modal reacts
    frames(800);
    CHECK_EQ(host.count(), size_t{1});
    CHECK(host.dismissTop());
    frames(800);
    CHECK_EQ(host.count(), size_t{0});
    CHECK(!ui::animator::active());
}

TEST(ui_sheet_stops_short_of_the_status_bar) {
    namespace m = ui::metrics;
    ui::View root{core::Rect{0, 0, 400, 300}};
    ui::ModalHost host;
    host.frame = root.bounds();
    root.add(&host);
    // Asked for the whole screen, a sheet takes what is left under the status bar.
    ui::Sheet* sheet = host.presentSheet(std::make_unique<ui::View>(), 300);
    settle();
    root.layoutIfNeeded();
    CHECK_EQ(sheet->contentView()->frame.y, m::kStatusBarHeight + m::kSheetTopGap + m::kSheetHeaderHeight);
    CHECK_EQ(sheet->contentView()->frame.bottom(), 300);
    CHECK_EQ(300 - m::kSheetMaxHeight, m::kStatusBarHeight + m::kSheetTopGap);
    host.dismissAll();
    settle();
    root.tickTree(hal::millis());

    // A host with no status bar above it keeps only the gap.
    host.topInset = 0;
    sheet = host.presentSheet(std::make_unique<ui::View>(), 300);
    settle();
    root.layoutIfNeeded();
    CHECK_EQ(sheet->contentView()->frame.y, m::kSheetTopGap + m::kSheetHeaderHeight);
    host.dismissAll();
    settle();
    root.tickTree(hal::millis());
}

TEST(ui_dim_darkens_in_both_appearances) {
    auto inked = [](const gfx::Canvas& c, core::Rect r) {
        int n = 0;
        for (int y = r.y; y < r.bottom(); ++y) {
            for (int x = r.x; x < r.right(); ++x) n += c.get(x, y);
        }
        return n;
    };
    core::Rect left{0, 0, 16, 16}, right{16, 0, 16, 16};
    gfx::Canvas c(32, 16);
    c.fillRect(right, gfx::kInk);
    // Light: half of the paper takes ink, ink stays.
    ui::drawDim(c, {0, 0, 32, 16}, 8);
    CHECK_EQ(inked(c, left), 128);
    CHECK_EQ(inked(c, right), 256);

    // Dark: the frame is shown inverted, so the dim removes ink instead. Paper
    // (shown black) stays, ink (shown white) loses half.
    c.clear();
    c.fillRect(right, gfx::kInk);
    ui::setDimForDarkAppearance(true);
    ui::drawDim(c, {0, 0, 32, 16}, 8);
    ui::setDimForDarkAppearance(false);
    CHECK_EQ(inked(c, left), 0);
    CHECK_EQ(inked(c, right), 128);
}
