// Home's pages: which app sits where in the grid, by id, so the order does not
// depend on the app table's. Kept in /data/home.json; the dock is fixed.
#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "sys/app.h"

namespace sys::shell {

class HomeLayout {
public:
    static constexpr int kColumns = 4;
    static constexpr int kRows = 2;
    static constexpr int kSlots = kColumns * kRows;  // icons on one page

    using Page = std::vector<std::string>;

    // Reads the text of home.json; anything that is not a layout leaves it empty
    // (reconcile then lays the apps out in table order).
    void parse(std::string_view text);
    std::string json() const;

    // Brings the layout in line with the grid apps of `table`: drops ids that are
    // gone or in the dock, closes the gaps on their pages, drops empty pages and
    // puts new apps after the last icon. Returns whether anything changed.
    bool reconcile(const std::vector<AppInfo>& table);

    const std::vector<Page>& pages() const { return pages_; }
    int pageCount() const { return static_cast<int>(pages_.size()); }
    // Puts `id` at `slot` of `page`, both as they are with `id` taken out (a page
    // past the last makes a new one). A page that overflows passes its last icon
    // to the front of the next, and a page left empty goes. Returns whether the
    // layout changed: false when `id` is not in the grid or ends where it was.
    bool move(std::string_view id, int page, int slot);
    // The page and slot of `id`; false when it is not in the grid.
    bool find(std::string_view id, int& page, int& slot) const;

private:
    std::vector<Page> pages_;
};

}  // namespace sys::shell
