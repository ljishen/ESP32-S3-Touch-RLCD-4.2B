#include <string>
#include <vector>

#include "sys/shell/home_layout.h"
#include "test.h"

using sys::AppInfo;
using sys::shell::HomeLayout;

namespace {

// Names, glyphs and screens do not matter to the layout: only ids and the dock.
std::vector<AppInfo> table(std::initializer_list<const char*> grid, std::initializer_list<const char*> dock = {}) {
    std::vector<AppInfo> apps;
    for (const char* id : dock) apps.push_back(AppInfo{id, "", "", nullptr, nullptr, nullptr, true});
    for (const char* id : grid) apps.push_back(AppInfo{id, "", "", nullptr, nullptr, nullptr, false});
    return apps;
}

std::vector<HomeLayout::Page> pages(std::initializer_list<HomeLayout::Page> list) { return list; }

}  // namespace

TEST(shell_home_layout_fills_pages_in_table_order) {
    HomeLayout layout;
    CHECK(layout.reconcile(table({"a", "b", "c", "d", "e", "f", "g", "h", "i"}, {"x", "y"})));
    CHECK(layout.pages() == pages({{"a", "b", "c", "d", "e", "f", "g", "h"}, {"i"}}));
    int page = -1, slot = -1;
    CHECK(layout.find("i", page, slot));
    CHECK_EQ(page, 1);
    CHECK_EQ(slot, 0);
    CHECK(!layout.find("x", page, slot));  // the dock is not in the grid
    CHECK(!layout.reconcile(table({"a", "b", "c", "d", "e", "f", "g", "h", "i"}, {"x", "y"})));
}

TEST(shell_home_layout_keeps_the_saved_order) {
    HomeLayout layout;
    layout.parse(R"({"version":1,"pages":[["c","a"],["b"]]})");
    CHECK(!layout.reconcile(table({"a", "b", "c"})));
    CHECK(layout.pages() == pages({{"c", "a"}, {"b"}}));
    // A new app goes after the last icon; one gone closes its gap and an emptied page goes.
    CHECK(layout.reconcile(table({"a", "c", "d"})));
    CHECK(layout.pages() == pages({{"c", "a", "d"}}));
}

TEST(shell_home_layout_opens_a_page_when_the_last_is_full) {
    HomeLayout layout;
    layout.parse(R"({"version":1,"pages":[["a"],["b","c","d","e","f","g","h","i"]]})");
    CHECK(layout.reconcile(table({"a", "b", "c", "d", "e", "f", "g", "h", "i", "j"})));
    CHECK(layout.pages() == pages({{"a"}, {"b", "c", "d", "e", "f", "g", "h", "i"}, {"j"}}));
}

TEST(shell_home_layout_drops_what_does_not_belong) {
    HomeLayout layout;
    // A dock app, an id listed twice and an empty page.
    layout.parse(R"({"version":1,"pages":[["a","x","b"],[],["a","c"]]})");
    CHECK(layout.reconcile(table({"a", "b", "c"}, {"x"})));
    CHECK(layout.pages() == pages({{"a", "b"}, {"c"}}));
}

TEST(shell_home_layout_ignores_what_is_not_a_layout) {
    for (const char* text : {"", "{not json", "[]", R"({"version":2,"pages":[["b"]]})", R"({"version":1})",
                             R"({"version":1,"pages":{}})"}) {
        HomeLayout layout;
        layout.parse(text);
        CHECK_EQ(layout.pageCount(), 0);
        layout.reconcile(table({"a", "b"}));
        CHECK(layout.pages() == pages({{"a", "b"}}));
    }
    // Past a page's places, the rest is left for reconcile.
    HomeLayout layout;
    layout.parse(R"({"version":1,"pages":[["a","b","c","d","e","f","g","h","i"],["z"],["z"]]})");
    CHECK_EQ(layout.pageCount(), 3);
    CHECK_EQ(static_cast<int>(layout.pages()[0].size()), HomeLayout::kSlots);
    layout.reconcile(table({"a", "b", "c", "d", "e", "f", "g", "h", "i", "z"}));
    CHECK(layout.pages() == pages({{"a", "b", "c", "d", "e", "f", "g", "h"}, {"z", "i"}}));
}

TEST(shell_home_layout_moves_an_icon) {
    HomeLayout layout;
    layout.parse(R"({"version":1,"pages":[["a","b","c","d","e","f","g","h"],["i"]]})");
    // Within a page: the others close up and make room.
    CHECK(layout.move("a", 0, 3));
    CHECK(layout.pages() == pages({{"b", "c", "d", "a", "e", "f", "g", "h"}, {"i"}}));
    // Onto a full page: its last icon goes to the front of the next.
    CHECK(layout.move("i", 0, 0));
    CHECK(layout.pages() == pages({{"i", "b", "c", "d", "a", "e", "f", "g"}, {"h"}}));
    // Past the end of a page it goes last; past the last page it makes a new one.
    CHECK(layout.move("b", 1, 99));
    CHECK(layout.pages() == pages({{"i", "c", "d", "a", "e", "f", "g"}, {"h", "b"}}));
    CHECK(layout.move("h", 5, 0));
    CHECK(layout.pages() == pages({{"i", "c", "d", "a", "e", "f", "g"}, {"b"}, {"h"}}));
    // A page left empty goes.
    CHECK(layout.move("b", 0, 0));
    CHECK(layout.pages() == pages({{"b", "i", "c", "d", "a", "e", "f", "g"}, {"h"}}));
    CHECK(!layout.move("zz", 0, 0));
    // Home writes home.json, on flash, only for a change.
    CHECK(!layout.move("i", 0, 1));
    CHECK(!layout.move("h", 1, 0));
    CHECK(!layout.move("h", 2, 0));
    CHECK(!layout.move("g", 0, 99));
    CHECK(layout.pages() == pages({{"b", "i", "c", "d", "a", "e", "f", "g"}, {"h"}}));
}

TEST(shell_home_layout_move_cascades_across_full_pages) {
    HomeLayout layout;
    layout.parse(R"({"version":1,"pages":[["a","b","c","d","e","f","g","h"],["i","j","k","l","m","n","o","p"],["q"]]})");
    CHECK(layout.move("q", 0, 0));
    CHECK(layout.pages() ==
          pages({{"q", "a", "b", "c", "d", "e", "f", "g"}, {"h", "i", "j", "k", "l", "m", "n", "o"}, {"p"}}));
}

TEST(shell_home_layout_round_trips) {
    HomeLayout layout;
    layout.reconcile(table({"a", "b", "c", "d", "e", "f", "g", "h", "i"}));
    HomeLayout again;
    again.parse(layout.json());
    CHECK(again.pages() == layout.pages());
}
