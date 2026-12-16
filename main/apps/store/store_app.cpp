#include "apps/store/store_app.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

#include <vector>

#include "apps/store/store_icons.h"
#include "core/app_manifest.h"
#include "core/l10n.h"
#include "svc/store.h"
#include "sys/app.h"
#include "ui/controls/alert.h"
#include "ui/controls/list_screen.h"
#include "ui/controls/progress.h"
#include "ui/nav_stack.h"

namespace app::store {

namespace {

namespace st = svc::store;

std::string sizeText(uint32_t bytes) { return std::to_string((bytes + 1023) / 1024) + " KB"; }

const char* failureText(st::Failure failure) {
    switch (failure) {
        case st::Failure::None: return "";
        case st::Failure::Network: return L("无法连接到商店。", "The store cannot be reached.");
        case st::Failure::BadSignature:
        case st::Failure::BadCatalog:
        case st::Failure::OldCatalog: return L("商店的目录未通过校验。", "The store's catalog did not pass the check.");
        case st::Failure::NotListed: return L("商店里没有这个应用。", "The store does not list this app.");
        case st::Failure::Revoked: return L("这个版本已被撤回。", "This version was withdrawn.");
        case st::Failure::NeedsUpdate: return L("需要更新系统软件。", "Needs a newer system version.");
        case st::Failure::Corrupt: return L("下载的文件已损坏。", "The download was damaged.");
        case st::Failure::NoSpace: return L("存储空间不足。", "Not enough storage.");
        case st::Failure::Storage: return L("无法写入存储。", "Storage cannot be written.");
        case st::Failure::Cancelled: return L("已取消。", "Cancelled.");
    }
    return "";
}

const st::Installed* installedOf(const st::Snapshot& s, const std::string& id) {
    for (const st::Installed& app : s.installed) {
        if (app.id == id) return &app;
    }
    return nullptr;
}

ui::Row action(std::string title, std::function<void()> run) {
    return {.title = std::move(title), .destructive = true, .onTap = std::move(run)};
}

std::string nameOf(const st::Listing& listing) { return L(listing.nameZh.c_str(), listing.nameEn.c_str()); }

// The catalog's name, else the app table's (an app no longer listed), else the id.
std::string titleOf(const st::Snapshot& s, const std::string& id) {
    if (const st::Listing* listing = s.catalog.find(id)) return nameOf(*listing);
    if (const sys::AppInfo* app = sys::findApp(id.c_str())) return app->name();
    return id;
}

// The failure of the last operation, for the page of the app it was for (the
// root's for a refresh), and only once it has ended.
const char* failureFor(const st::Snapshot& s, const std::string& id) {
    return s.phase == st::Phase::Idle && s.lastId == id ? failureText(s.failure) : "";
}

// A refresh in progress, which Cancel stops: with no network it can take
// kGiveUpMs before it fails.
void checkingRows(ui::ListBuilder& b) {
    b.row({.title = L("正在检查…", "Checking…"), .accessory = ui::Accessory::spinner()});
    b.row(action(L("取消", "Cancel"), [] { st::cancel(); }));
}

// A list that follows the store: rebuilt whenever its state moves.
class StoreScreen : public ui::ListScreen {
public:
    using ui::ListScreen::ListScreen;
    void onAppear() override {
        seen_ = st::version();
        ui::ListScreen::onAppear();
    }
    void tick(uint32_t nowMs) override {
        ui::ListScreen::tick(nowMs);
        if (st::version() == seen_) return;
        seen_ = st::version();
        reload();
    }

private:
    uint32_t seen_ = 0;
};

class AppPage;
AppPage* gAppPage = nullptr;  // the one on screen, for route()

// One app: what it is, and what can be done with it.
class AppPage : public StoreScreen {
public:
    explicit AppPage(std::string id) : StoreScreen(titleOf(st::snapshot(), id), false), id_(std::move(id)) {
        gAppPage = this;
    }
    ~AppPage() override {
        if (gAppPage == this) gAppPage = nullptr;
    }
    const std::string& id() const { return id_; }

    void tick(uint32_t nowMs) override {
        StoreScreen::tick(nowMs);
        // Open waits for the app table, which is read again after the store's change.
        if (openable() != openable_) reload();
    }

    void build(ui::ListBuilder& b) override {
        st::Snapshot s = st::snapshot();
        openable_ = openable();  // before any return, or tick() reloads every frame
        const st::Listing* listing = s.catalog.find(id_);
        const st::Installed* have = installedOf(s, id_);
        bool busy = s.phase != st::Phase::Idle && s.busyId == id_;

        b.section({}, id_);
        if (listing != nullptr) {
            b.row({.title = nameOf(*listing), .subtitle = L("版本 ", "Version ") + listing->version,
                   .value = sizeText(listing->bytes())});
        }
        if (have != nullptr && (listing == nullptr || have->version != listing->version)) {
            b.row({.title = L("已安装的版本", "Installed version"), .value = have->version});
        }

        b.section({}, failureFor(s, id_));
        if (s.phase == st::Phase::Checking) {
            checkingRows(b);
            return;
        }
        if (busy) {
            if (s.phase == st::Phase::Downloading) {
                auto bar = std::make_unique<ui::ProgressBar>();
                bar->frame.w = 120;
                bar->setValue(s.progress);
                b.row({.title = L("正在下载", "Downloading"), .accessory = ui::Accessory::custom(std::move(bar))});
                b.row(action(L("取消", "Cancel"), [] { st::cancel(); }));
            } else {
                b.row({.title = s.phase == st::Phase::Removing ? L("正在删除…", "Removing…") : L("正在安装…", "Installing…"),
                       .accessory = ui::Accessory::spinner()});
            }
            return;
        }
        bool idle = s.phase == st::Phase::Idle;
        if (listing != nullptr && listing->api > core::kAppApiLevel) {
            b.row({.title = L("需要更新系统软件", "Needs a newer system version")});
        } else if (listing != nullptr && (have == nullptr || have->version != listing->version) && idle) {
            b.row(action(have == nullptr ? L("安装", "Install") : L("更新", "Update"),
                         [id = id_] { st::install(id); }));
        }
        if (have != nullptr && idle) {
            if (openable_) b.row(action(L("打开", "Open"), [id = id_] { sys::openApp(id.c_str()); }));
            ui::Row remove = action(L("删除应用", "Remove App"), [this] { confirmRemove(); });
            b.row(std::move(remove));
        }
    }

private:
    std::string id_;
    bool openable_ = false;

    bool openable() const { return sys::findApp(id_.c_str()) != nullptr; }

    void confirmRemove() {
        ui::Alert::show(L("删除这个应用？", "Remove this app?"),
                        L("应用和它保存的数据都会被删除。", "The app and the data it saved are deleted."),
                        {{.label = L("取消", "Cancel"), .role = ui::AlertButton::Role::Cancel},
                         {.label = L("删除", "Remove"),
                          .role = ui::AlertButton::Role::Destructive,
                          .action = [id = id_] { st::remove(id); }}});
    }
};

// The catalog: every app it lists, then those installed that it no longer does.
// A row shows the app's icon and acts from its capsule (Get, Update, Open, or
// the download's ring); the rest of the row opens the app's page.
class RootPage : public StoreScreen {
public:
    RootPage() : StoreScreen(L("商店", "Store"), true) {}

    void onAppear() override {
        // Opening the store asks for the catalog until it has one; "Check Again" asks again.
        st::Snapshot s = st::snapshot();
        if (!s.haveCatalog && s.phase == st::Phase::Idle) st::refresh();
        icons().retry();
        StoreScreen::onAppear();
    }

    void tick(uint32_t nowMs) override {
        StoreScreen::tick(nowMs);
        // A local glyph is the app table's, freed when the table is rebuilt.
        if (sys::appsVersion() != appsSeen_ || icons().version() != iconsSeen_) reload();
        // Only the rows on screen fetch their icons, and not while an operation
        // runs: hal::http does one transfer at a time, and an icon waiting for
        // the operation's would hold the other worker as long.
        if (!idle_) return;
        int top = scroll().toScreen({0, 0}).y, bottom = top + scroll().frame.h;
        for (const auto& [row, listing] : listed_) {
            if (row >= list().rowCount()) continue;
            core::Rect frame = list().rowFrame(row);
            int y = list().toScreen({0, frame.y}).y;
            if (y < bottom && y + frame.h > top) icons().want(catalog_.apps[listing]);
        }
    }

    void build(ui::ListBuilder& b) override {
        st::Snapshot s = st::snapshot();
        appsSeen_ = sys::appsVersion();
        iconsSeen_ = icons().version();
        listed_.clear();
        bool checking = s.phase == st::Phase::Checking;
        idle_ = s.phase == st::Phase::Idle;
        if (!s.haveCatalog) {
            catalog_ = {};
            // Installed apps can still be opened and removed without one.
            b.section({}, failureFor(s, {}));
            if (checking) {
                checkingRows(b);
            } else {
                b.row(action(L("重试", "Try Again"), [] { st::refresh(); }));
            }
            for (size_t i = 0; i < s.installed.size(); ++i) {
                if (i == 0) b.section(L("已安装", "Installed"));
                b.row(unlisted(s, s.installed[i]));
            }
            return;
        }
        // This build's rows point at no other icons; the rows before it are
        // replaced before the next draw.
        if (s.catalog.serial != catalog_.serial || catalog_.apps.empty()) icons().keepOnly(s.catalog);
        b.section(L("应用", "Apps"));
        size_t row = 0;
        for (size_t i = 0; i < s.catalog.apps.size(); ++i) {
            const st::Listing& listing = s.catalog.apps[i];
            listed_.emplace_back(row++, i);
            std::string detail = listing.api > core::kAppApiLevel ? L("需要更新系统软件", "Needs a newer system version")
                                                                  : listing.version + " · " + sizeText(listing.bytes());
            b.row(appRow(listing.id, nameOf(listing), std::move(detail), icons().find(listing), capsule(s, listing.id, &listing)));
        }
        bool header = false;
        for (const st::Installed& app : s.installed) {
            if (s.catalog.find(app.id) != nullptr) continue;
            if (!header) b.section(L("不在商店中", "No Longer in the Store"));
            header = true;
            b.row(unlisted(s, app));
        }
        b.section({}, failureFor(s, {}));
        if (checking) {
            checkingRows(b);
        } else {
            b.row(action(L("再次检查", "Check Again"), [] {
                icons().retry();
                st::refresh();
            }));
        }
        catalog_ = std::move(s.catalog);
    }

private:
    st::Catalog catalog_;                             // as the rows show it
    std::vector<std::pair<size_t, size_t>> listed_;  // row, its listing in catalog_
    uint32_t appsSeen_ = 0;
    uint32_t iconsSeen_ = 0;
    bool idle_ = false;  // the store, as of the last build

    ui::Row appRow(const std::string& id, std::string title, std::string detail, const gfx::Bitmap* icon,
                   ui::Accessory accessory) {
        return {.icon = icon,
                .appIcon = true,
                .title = std::move(title),
                .subtitle = std::move(detail),
                .accessory = std::move(accessory),
                .onTap = [this, id] { nav()->push(std::make_unique<AppPage>(id)); }};
    }

    // An installed app the catalog does not list (or no catalog yet), with
    // the glyph of its package.
    ui::Row unlisted(const st::Snapshot& s, const st::Installed& app) {
        const sys::AppInfo* info = sys::findApp(app.id.c_str());
        return appRow(app.id, titleOf(s, app.id), app.version, info != nullptr ? info->glyph : nullptr,
                      capsule(s, app.id, nullptr));
    }

    // What the row's capsule does for the app: a download's ring or a spinner
    // while it is busy, else Get or Update when the catalog has a version it
    // can install, else Open once installed. Get and Update are disabled while
    // another operation runs, Open until the app table has the app.
    static ui::Accessory capsule(const st::Snapshot& s, const std::string& id, const st::Listing* listing) {
        bool idle = s.phase == st::Phase::Idle;
        if (!idle && s.busyId == id) {
            if (s.phase == st::Phase::Downloading) return ui::Accessory::progress(s.progress, [] { st::cancel(); });
            return ui::Accessory::spinner();
        }
        const st::Installed* have = installedOf(s, id);
        bool installable = listing != nullptr && listing->api <= core::kAppApiLevel;
        if (installable && (have == nullptr || have->version != listing->version)) {
            std::function<void()> get;
            if (idle) get = [id] { st::install(id); };
            return ui::Accessory::button(have == nullptr ? L("获取", "Get") : L("更新", "Update"), false, std::move(get));
        }
        if (have == nullptr) return {};
        std::function<void()> open;
        if (sys::findApp(id.c_str()) != nullptr) open = [id] { sys::openApp(id.c_str()); };
        return ui::Accessory::button(L("打开", "Open"), true, std::move(open));
    }
};

}  // namespace

std::unique_ptr<ui::Screen> makeRoot() { return std::make_unique<RootPage>(); }

void openRoute(ui::NavStack& nav, const char* route) {
    std::string_view r = route;
    if (!r.starts_with(st::kAppPageRoute) || r.size() == std::size(st::kAppPageRoute) - 1) return;
    nav.popToRoot(false);
    nav.push(std::make_unique<AppPage>(std::string(r.substr(std::size(st::kAppPageRoute) - 1))), false);
}

std::string route(const ui::NavStack& nav) {
    return gAppPage != nullptr && nav.top() == gAppPage ? st::kAppPageRoute + gAppPage->id() : "";
}

}  // namespace app::store
