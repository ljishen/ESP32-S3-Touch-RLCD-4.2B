// ListView: building, reloading without losing the offset, taps, switches, swipe
// to delete.
#include <string>
#include <vector>

#include "test.h"
#include "ui/controls/list_screen.h"
#include "ui/controls/list_view.h"
#include "ui_controls_test_util.h"

namespace {

using uitest::Stage;
namespace m = ui::metrics;

struct List : Stage {
    ui::ScrollView scroll;
    ui::ListView list;
    std::vector<std::string> items;
    std::string log;
    bool flag = false;

    explicit List(int count) {
        for (int i = 0; i < count; ++i) items.push_back("Item " + std::to_string(i));
        scroll.frame = {0, 0, 400, 300};
        root.add(&scroll);
        list.attach(scroll);
        list.builder = [this](ui::ListBuilder& b) {
            b.section("HEADER");
            b.row({.title = "Flag",
                   .accessory = ui::Accessory::toggle(&flag, [this](bool) {
                       log += 'f';
                       list.reload();
                   })});
            b.section();
            for (size_t i = 0; i < items.size(); ++i) {
                b.row({.title = items[i],
                       .onTap =
                           [this, i] {
                               log += 't';
                               log += std::to_string(i);
                               list.reload();  // as a screen refreshing from a snapshot would
                           },
                       .onDelete = [this, i] {
                           items.erase(items.begin() + static_cast<long>(i));
                           list.reload();
                       }});
            }
        };
        layout();
    }
    // Screen position of the middle of item i.
    core::Point item(size_t i) {
        core::Rect r = list.rowFrame(1 + i);
        return {r.midX(), r.midY() - scroll.offset()};
    }
};

}  // namespace

TEST(ui_controls_list_lays_out_sections_per_the_metrics) {
    List l(3);
    CHECK_EQ(l.list.rowCount(), 4u);
    core::Rect flag = l.list.rowFrame(0), first = l.list.rowFrame(1), last = l.list.rowFrame(3);
    CHECK_EQ(flag.x, m::kSectionInset);
    CHECK_EQ(flag.w, 400 - 2 * m::kSectionInset);
    CHECK_EQ(flag.h, m::kRowHeight);
    // Top padding, then the header line and its gap above the first card.
    CHECK_EQ(flag.y, m::kListTopPadding + 17 + m::kSectionHeaderGap);
    CHECK_EQ(first.y, flag.bottom() + m::kSectionGap);
    CHECK_EQ(last.y, first.y + 2 * m::kRowHeight);
    CHECK_EQ(l.list.contentHeight(), last.bottom() + m::kListBottomPadding);
    CHECK_EQ(l.scroll.contentLength(), l.list.contentHeight());
    CHECK_EQ(l.list.row(2).title, std::string("Item 1"));

    ui::ListBuilder b;
    b.row({.title = "Loose"});  // a row before any section opens one
    b.row({.title = "Two lines", .subtitle = "Detail"});
    l.list.builder = [](ui::ListBuilder& builder) {
        builder.row({.title = "Tall", .subtitle = "Detail"});
    };
    l.list.reload();
    CHECK_EQ(l.list.rowCount(), 1u);
    CHECK_EQ(l.list.rowFrame(0).h, m::kRowHeightSubtitle);
}

TEST(ui_controls_list_reload_keeps_the_scroll_offset) {
    List l(30);
    l.scroll.scrollTo(300);
    l.layout();
    l.items[4] = "Renamed";
    l.list.reload();
    l.layout();
    CHECK_EQ(l.scroll.offset(), 300);
    CHECK_EQ(l.list.row(5).title, std::string("Renamed"));

    // Tapping a row whose handler reloads the list is safe and stays in place.
    l.tap(l.item(8));
    l.layout();
    CHECK_EQ(l.log, std::string("t8"));
    CHECK_EQ(l.scroll.offset(), 300);

    // A much shorter list cannot keep the offset: it ends at its new end.
    l.items.resize(2);
    l.list.reload();
    l.layout();
    CHECK_EQ(l.list.rowCount(), 3u);
    CHECK_EQ(l.scroll.offset(), l.scroll.maxOffset());
    l.settle();
}

TEST(ui_controls_list_row_tap_and_scroll_do_not_mix) {
    List l(30);
    core::Point p = l.item(2);
    l.finger.down(p.x, p.y);
    l.finger.move(0, -60, 6);  // becomes a scroll
    l.finger.up();
    l.settle();
    CHECK_EQ(l.log, std::string());
    CHECK(l.scroll.offset() > 40);
    l.scroll.scrollTo(0);
    l.layout();
    l.tap(l.item(2));
    CHECK_EQ(l.log, std::string("t2"));
}

TEST(ui_controls_list_switch_writes_its_flag_and_survives_reload) {
    List l(2);
    core::Rect row = l.list.rowFrame(0);
    int x = row.right() - m::kRowInset - m::kSwitchWidth / 2;
    l.tap(x, row.midY());
    CHECK(l.flag);
    CHECK_EQ(l.log, std::string("f"));
    // The handler reloaded the list mid-toggle; the knob is still travelling.
    CHECK(ui::animator::active());
    l.settle();
    l.tap(x, row.midY());
    CHECK(!l.flag);
    // A reload with a changed value moves the existing switch.
    l.flag = true;
    l.list.reload();
    l.settle();
    l.tap(x, row.midY());
    CHECK(!l.flag);
    CHECK_EQ(l.log, std::string("fff"));
    // The rest of a switch row is not tappable.
    l.tap(row.x + 40, row.midY());
    CHECK_EQ(l.log, std::string("fff"));
}

TEST(ui_controls_list_swipe_opens_closes_and_deletes) {
    List l(4);
    core::Point p = l.item(1);
    // A short swipe left leaves the row open on its delete capsule.
    l.drag(p.x + 100, p.y, -60, 0);
    l.settle();
    CHECK_EQ(l.items.size(), 4u);
    // A tap on the open row away from the capsule closes it and is not a row tap.
    l.tap(p.x - 100, p.y);
    l.settle();
    CHECK_EQ(l.log, std::string());
    l.tap(p.x - 100, p.y);
    CHECK_EQ(l.log, std::string("t1"));

    // Open again; touching another row closes this one.
    l.drag(p.x + 100, p.y, -60, 0);
    l.settle();
    l.tap(l.item(3));
    l.settle();
    core::Rect row = l.list.rowFrame(2);
    l.tap(row.right() - 20, p.y);  // where the capsule was: now an ordinary tap
    CHECK_EQ(l.items.size(), 4u);

    // Open and tap the capsule.
    l.drag(p.x + 100, p.y, -60, 0);
    l.settle();
    l.tap(row.right() - 20, p.y);
    l.settle();
    l.layout();
    CHECK_EQ(l.items.size(), 3u);
    CHECK_EQ(l.items[1], std::string("Item 2"));
    CHECK_EQ(l.list.rowCount(), 4u);

    // A swipe across most of the row deletes without a second tap.
    l.drag(p.x + 150, p.y, -260, 0);
    l.settle();
    l.layout();
    CHECK_EQ(l.items.size(), 2u);
    CHECK_EQ(l.items[1], std::string("Item 3"));

    // A swipe to the right, or a barely started one, does nothing.
    l.drag(p.x, p.y, 80, 0);
    l.drag(p.x, p.y, -20, 0);
    l.settle();
    CHECK_EQ(l.items.size(), 2u);
}

TEST(ui_controls_list_screen_builds_on_appear) {
    struct Settings : ui::ListScreen {
        int builds = 0;
        Settings() : ListScreen("Settings") {}
        void build(ui::ListBuilder& b) override {
            ++builds;
            b.row({.title = "Wi-Fi", .accessory = ui::Accessory::chevron()});
        }
    };
    Stage s;
    Settings screen;
    screen.frame = s.root.bounds();
    s.root.add(&screen);
    s.layout();
    CHECK(screen.largeTitle);
    CHECK_EQ(screen.list().rowCount(), 1u);
    CHECK_EQ(screen.scroll().leadingInset(), m::kLargeTitleHeight);
    int before = screen.builds;
    screen.onAppear();
    CHECK_EQ(screen.builds, before + 1);
    screen.scroll().scrollTo(0);
    CHECK_EQ(screen.scrollOffset(), 0);
}

// A row's capsule or stop ring keeps a press through a reload of the same
// rows; when the rows move, the press ends without running the row that moved
// under it.
TEST(ui_controls_list_button_press_survives_reload_but_not_a_shifted_row) {
    Stage s;
    ui::ScrollView scroll;
    ui::ListView list;
    std::vector<std::string> names = {"A", "B", "C"};
    std::string log;
    float progress = -1;  // B shows a ring from 0 up
    scroll.frame = {0, 0, 400, 300};
    s.root.add(&scroll);
    list.attach(scroll);
    list.builder = [&](ui::ListBuilder& b) {
        for (const std::string& name : names) {
            auto tap = [&log, name] { log += name; };
            b.row({.title = name,
                   .accessory = name == "B" && progress >= 0 ? ui::Accessory::progress(progress, tap)
                                                             : ui::Accessory::button("Go", false, tap)});
        }
    };
    s.layout();
    auto capsule = [&](size_t i) {
        core::Rect r = list.rowFrame(i);
        return core::Point{r.right() - m::kRowInset - 12, r.midY()};
    };

    s.finger.down(capsule(1).x, capsule(1).y);
    list.reload();
    s.finger.up();
    CHECK_EQ(log, std::string("B"));

    log.clear();
    progress = 0;
    list.reload();
    s.finger.down(capsule(1).x, capsule(1).y);
    progress = 0.5f;  // a download moving on
    list.reload();
    s.finger.up();
    CHECK_EQ(log, std::string("B"));
    progress = -1;
    list.reload();

    log.clear();
    s.finger.down(capsule(1).x, capsule(1).y);
    names.erase(names.begin());  // B moves up; C comes under the finger
    list.reload();
    s.layout();
    s.finger.up();
    CHECK_EQ(log, std::string(""));
}

// A row that a reload leaves out while it is pressed runs nothing on release:
// neither its own action nor its capsule's.
TEST(ui_controls_list_a_row_reloaded_away_while_pressed_does_nothing) {
    Stage s;
    ui::ScrollView scroll;
    ui::ListView list;
    std::vector<std::string> names = {"A", "B", "C"};
    std::string log;
    scroll.frame = {0, 0, 400, 300};
    s.root.add(&scroll);
    list.attach(scroll);
    list.builder = [&](ui::ListBuilder& b) {
        for (const std::string& name : names) {
            b.row({.title = name,
                   .accessory = ui::Accessory::button("Go", false, [&log, name] { log += "go" + name; }),
                   .onTap = [&log, name] { log += name; }});
        }
    };
    s.layout();
    for (bool capsule : {false, true}) {
        core::Rect r = list.rowFrame(2);
        core::Point at = capsule ? core::Point{r.right() - m::kRowInset - 12, r.midY()} : core::Point{60, r.midY()};
        s.finger.down(at.x, at.y);
        names.pop_back();
        list.reload();
        s.finger.up();
        CHECK_EQ(log, std::string(""));
        names.push_back("C");
        list.reload();
        s.layout();
    }
    // The spare comes back as a row that acts.
    core::Rect r = list.rowFrame(2);
    s.tap(60, r.midY());
    CHECK_EQ(log, std::string("C"));
}

// Rows are reused by place: a row that moved up under the finger is not the one it pressed.
TEST(ui_controls_list_a_press_does_not_pass_to_the_row_that_moves_under_it) {
    List s(4);
    const core::Point at = s.item(1);
    s.finger.down(at.x, at.y);
    s.items.erase(s.items.begin());
    s.list.reload();
    s.finger.up();
    CHECK_EQ(s.log, std::string(""));
    s.layout();
    s.tap(s.item(1));
    CHECK_EQ(s.log, std::string("t1"));
}

// A header sits above the first section, as tall as it says, and the
// sections follow it.
TEST(ui_controls_list_header_comes_before_the_sections) {
    Stage s;
    ui::ScrollView scroll;
    ui::ListView list;
    ui::View header;
    int height = 50;
    scroll.frame = {0, 0, 400, 300};
    s.root.add(&scroll);
    list.attach(scroll);
    list.builder = [](ui::ListBuilder& b) { b.row({.title = "Row"}); };
    list.setHeader(&header, [&](int width) {
        CHECK_EQ(width, 400);
        return height;
    });
    s.layout();
    CHECK_EQ(header.frame.y, 0);
    CHECK_EQ(header.frame.h, 50);
    CHECK_EQ(list.rowFrame(0).y, 50);
    height = 80;
    list.reload();
    CHECK_EQ(list.rowFrame(0).y, 80);
    list.setHeader(nullptr);
    CHECK_EQ(list.rowFrame(0).y, m::kListTopPadding);
}
