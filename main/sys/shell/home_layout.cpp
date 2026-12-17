#include "sys/shell/home_layout.h"

#include <algorithm>
#include <cstring>

#include "core/json.h"

namespace sys::shell {

void HomeLayout::parse(std::string_view text) {
    pages_.clear();
    bool ok = false;
    core::Json root = core::Json::parse(text, &ok);
    if (!ok || !root.isObject() || root["version"].asInt() != 1 || !root["pages"].isArray()) return;
    for (const core::Json& page : root["pages"].items()) {
        if (!page.isArray()) continue;
        Page ids;
        for (const core::Json& id : page.items()) {
            if (static_cast<int>(ids.size()) == kSlots) break;
            if (id.isString() && !id.asString().empty()) ids.push_back(id.asString());
        }
        pages_.push_back(std::move(ids));
    }
}

std::string HomeLayout::json() const {
    core::Json pages = core::Json::array();
    for (const Page& page : pages_) {
        core::Json ids = core::Json::array();
        for (const std::string& id : page) ids.push(id);
        pages.push(std::move(ids));
    }
    core::Json root = core::Json::object();
    root.set("version", 1);
    root.set("pages", std::move(pages));
    return root.dump();
}

bool HomeLayout::reconcile(const std::vector<AppInfo>& table) {
    auto inGrid = [&](std::string_view id) {
        return std::any_of(table.begin(), table.end(), [&](const AppInfo& app) { return !app.dock && id == app.id; });
    };
    bool changed = false;
    std::vector<std::string> seen;
    for (Page& page : pages_) {
        auto gone = std::remove_if(page.begin(), page.end(), [&](const std::string& id) {
            // An id listed twice keeps its first place.
            bool drop = !inGrid(id) || std::find(seen.begin(), seen.end(), id) != seen.end();
            if (!drop) seen.push_back(id);
            return drop;
        });
        changed |= gone != page.end();
        page.erase(gone, page.end());
    }
    auto empty = std::remove_if(pages_.begin(), pages_.end(), [](const Page& page) { return page.empty(); });
    changed |= empty != pages_.end();
    pages_.erase(empty, pages_.end());
    for (const AppInfo& app : table) {
        if (app.dock || std::find(seen.begin(), seen.end(), app.id) != seen.end()) continue;
        if (pages_.empty() || static_cast<int>(pages_.back().size()) == kSlots) pages_.emplace_back();
        pages_.back().push_back(app.id);
        seen.push_back(app.id);
        changed = true;
    }
    return changed;
}

bool HomeLayout::move(std::string_view id, int page, int slot) {
    int from = 0, at = 0;
    if (!find(id, from, at)) return false;
    const std::vector<Page> before = pages_;
    std::string moved = std::move(pages_[from][at]);
    pages_[from].erase(pages_[from].begin() + at);
    page = std::clamp(page, 0, static_cast<int>(pages_.size()));
    if (page == static_cast<int>(pages_.size())) pages_.emplace_back();
    slot = std::clamp(slot, 0, static_cast<int>(pages_[page].size()));
    pages_[page].insert(pages_[page].begin() + slot, std::move(moved));
    for (size_t p = page; static_cast<int>(pages_[p].size()) > kSlots; ++p) {
        if (p + 1 == pages_.size()) pages_.emplace_back();
        pages_[p + 1].insert(pages_[p + 1].begin(), std::move(pages_[p].back()));
        pages_[p].pop_back();
    }
    std::erase_if(pages_, [](const Page& p) { return p.empty(); });
    return pages_ != before;
}

bool HomeLayout::find(std::string_view id, int& page, int& slot) const {
    for (size_t p = 0; p < pages_.size(); ++p) {
        auto at = std::find(pages_[p].begin(), pages_[p].end(), id);
        if (at != pages_[p].end()) {
            page = static_cast<int>(p);
            slot = static_cast<int>(at - pages_[p].begin());
            return true;
        }
    }
    return false;
}

}  // namespace sys::shell
