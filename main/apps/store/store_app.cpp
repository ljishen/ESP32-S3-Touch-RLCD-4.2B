#include "apps/store/store_app.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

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
class RootPage : public StoreScreen {
public:
    RootPage() : StoreScreen(L("商店", "Store"), true) {}

    void onAppear() override {
        // Opening the store asks for the catalog until it has one; "Check Again" asks again.
        st::Snapshot s = st::snapshot();
        if (!s.haveCatalog && s.phase == st::Phase::Idle) st::refresh();
        StoreScreen::onAppear();
    }

    void build(ui::ListBuilder& b) override {
        st::Snapshot s = st::snapshot();
        bool checking = s.phase == st::Phase::Checking;
        if (!s.haveCatalog) {
            // Installed apps can still be opened and removed without one.
            b.section({}, failureFor(s, {}));
            if (checking) {
                checkingRows(b);
            } else {
                b.row(action(L("重试", "Try Again"), [] { st::refresh(); }));
            }
            for (size_t i = 0; i < s.installed.size(); ++i) {
                if (i == 0) b.section(L("已安装", "Installed"));
                b.row(link(s.installed[i].id, titleOf(s, s.installed[i].id), s.installed[i].version));
            }
            return;
        }
        b.section(L("应用", "Apps"));
        for (const st::Listing& listing : s.catalog.apps) {
            const st::Installed* have = installedOf(s, listing.id);
            std::string state = s.phase != st::Phase::Idle && s.busyId == listing.id ? L("进行中", "In progress")
                                : have == nullptr                                    ? ""
                                : have->version == listing.version                   ? L("已安装", "Installed")
                                                                                     : L("可更新", "Update");
            b.row(link(listing.id, nameOf(listing), std::move(state)));
        }
        bool header = false;
        for (const st::Installed& app : s.installed) {
            if (s.catalog.find(app.id) != nullptr) continue;
            if (!header) b.section(L("不在商店中", "No Longer in the Store"));
            header = true;
            b.row(link(app.id, titleOf(s, app.id), app.version));
        }
        b.section({}, failureFor(s, {}));
        if (checking) {
            checkingRows(b);
        } else {
            b.row(action(L("再次检查", "Check Again"), [] { st::refresh(); }));
        }
    }

private:
    ui::Row link(const std::string& id, std::string title, std::string value) {
        return {.title = std::move(title),
                .value = std::move(value),
                .accessory = ui::Accessory::chevron(),
                .onTap = [this, id] { nav()->push(std::make_unique<AppPage>(id)); }};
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
