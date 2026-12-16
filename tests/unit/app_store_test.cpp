// The Store app driven on a navigation stack without the shell, against the
// fixture catalog in tests/fixtures/store (served as the release would be).
#include <stdlib.h>

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include "apps/store/store_app.h"
#include "apps/store/store_icons.h"
#include "core/app_manifest.h"
#include "core/l10n.h"
#include "core/sha256.h"
#include "platform/host/host.h"
#include "svc/mcp.h"
#include "svc/network.h"
#include "svc/settings.h"
#include "svc/store.h"
#include "sys/app.h"
#include "sys/runtime.h"
#include "sys/shell/parts.h"
#include "test.h"
#include "ui/controls/alert.h"
#include "ui/controls/control_metrics.h"
#include "ui/controls/list_screen.h"
#include "ui/nav_stack.h"
#include "ui/sheet.h"
#include "ui_controls_test_util.h"
#include "wasm/package.h"

namespace {

namespace stdfs = std::filesystem;
namespace st = svc::store;

std::string fixture(const std::string& name) {
    std::string here = __FILE__;
    std::ifstream file(here.substr(0, here.rfind('/')) + "/../fixtures/store/" + name, std::ios::binary);
    std::stringstream text;
    text << file.rdbuf();
    return text.str();
}

constexpr const char* kCounterIcon = "example.counter-1.0.0-icon.pbm";

struct Rig {
    std::string root;
    bool online = true;
    std::map<std::string, std::string> replaced;  // asset name -> body served instead
    std::vector<std::string> requests;
    uitest::Stage stage;
    ui::NavStack nav;
    ui::ModalHost modals;

    Rig() {
        std::string pattern = (stdfs::temp_directory_path() / "store-app-XXXXXX").string();
        root = mkdtemp(pattern.data());
        stdfs::create_directories(root + "/data");
        host::reset();
        host::setStorageRoot(root);
        host::setNetworks({{"Home", "", -55}});
        host::setHttpHandler([this](const hal::http::Request& request) {
            hal::http::Response response;
            std::string name = request.url.substr(std::string(st::kReleaseUrl).size());
            requests.push_back(name);
            std::string body = !online                         ? ""
                               : replaced.contains(name)      ? replaced[name]
                               : name.starts_with("catalog.") ? fixture(name)
                                                              : fixture("files/" + name);
            response.status = body.empty() ? 404 : 200;
            if (request.onData) request.onData(reinterpret_cast<const uint8_t*>(body.data()), body.size());
            return response;
        });
        svc::settings::begin();
        core::setLanguage(core::Language::English);  // after begin(), which applies the saved one
        svc::network::begin();
        svc::network::join("Home", "");
        wasm::installApps();  // the store's prepare(), and the app table read again after a change
        nav.frame = modals.frame = stage.root.bounds();
        nav.setInsets(20, 12);
        stage.root.add(&nav);
        stage.root.add(&modals);
        modals.makeCurrent();
        app::store::icons().keepOnly({});  // the cache outlives a test
    }
    ~Rig() {
        sys::setInstalledApps({});  // for the tests after this one
        host::holdWorkers(false);
        std::error_code ec;
        stdfs::remove_all(root, ec);
    }
    void open() {
        nav.push(app::store::makeRoot(), false);
        run(2000);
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
    bool has(const std::string& title) { return find(title) >= 0; }
    std::string value(const std::string& title) {
        int index = find(title);
        return index < 0 ? "<no row>" : page()->list().row(static_cast<size_t>(index)).value;
    }
    int fetched(const std::string& name) const { return static_cast<int>(std::count(requests.begin(), requests.end(), name)); }
    const ui::Row* row(const std::string& title) {
        int index = find(title);
        return index < 0 ? nullptr : &page()->list().row(static_cast<size_t>(index));
    }
    // The row's capsule: its title (with " (off)" when disabled), "<ring>"
    // for a download, "<spinner>", or "" for none.
    std::string capsule(const std::string& title) {
        const ui::Row* r = row(title);
        if (r == nullptr) return "<no row>";
        switch (r->accessory.kind) {
            case ui::Accessory::Kind::Button: return r->accessory.title + (r->accessory.onTap ? "" : " (off)");
            case ui::Accessory::Kind::Progress: return "<ring>";
            case ui::Accessory::Kind::Spinner: return "<spinner>";
            default: return "";
        }
    }
    bool tapCapsule(const std::string& title) {
        int index = find(title);
        if (index < 0) return false;
        core::Rect frame = page()->list().rowFrame(static_cast<size_t>(index));
        page()->scroll().reveal(frame.y, frame.h, false);
        stage.layout();
        // Inside the narrowest capsule, at the row's trailing end.
        stage.tap(page()->list().toScreen({frame.right() - ui::metrics::kRowInset - 12, frame.midY()}));
        run(600);
        return true;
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
};

}  // namespace

TEST(store_app_installs_and_removes_an_app) {
    Rig rig;
    rig.open();
    CHECK(rig.has("Counter"));
    CHECK_EQ(rig.capsule("Counter"), std::string("Get"));

    CHECK(rig.tap("Counter"));
    CHECK(rig.has("Install"));
    CHECK(!rig.has("Open"));
    CHECK(rig.tap("Install"));
    CHECK_EQ(st::installed().size(), size_t{1});
    CHECK(rig.has("Open"));
    CHECK(rig.has("Remove App"));
    CHECK(!rig.has("Install"));

    rig.nav.pop();
    rig.run(600);
    CHECK_EQ(rig.capsule("Counter"), std::string("Open"));

    CHECK(rig.tap("Counter"));
    CHECK(rig.tap("Remove App"));
    CHECK_EQ(rig.modals.count(), 1u);
    CHECK_EQ(st::installed().size(), size_t{1});  // not before the confirmation
    if (rig.modals.count() != 1) return;
    auto* alert = static_cast<ui::Alert*>(rig.modals.top());
    rig.stage.layout();
    rig.stage.tap(uitest::centre(alert->buttonRect(1)));
    rig.run(1000);
    CHECK(st::installed().empty());
    CHECK(rig.has("Install"));
}

// Removed in the Store app, the app leaves the app table and Home's page (the
// shell reloads Home when the table changes); /data/home.json no longer names it.
TEST(store_app_removal_takes_the_app_off_home) {
    Rig rig;
    sys::shell::HomeView home;
    sys::onAppsChanged([&] { home.reload(); });
    struct Unhook {
        ~Unhook() { sys::onAppsChanged({}); }  // before home goes, on every way out
    } unhook;
    rig.open();
    CHECK(rig.tap("Counter"));
    CHECK(rig.tap("Install"));
    rig.run(1000);
    CHECK(sys::findApp("example.counter") != nullptr);
    int page = 0, slot = 0;
    CHECK(home.layout().find("example.counter", page, slot));

    CHECK(rig.tap("Remove App"));
    CHECK_EQ(rig.modals.count(), 1u);
    if (rig.modals.count() != 1) return;
    auto* alert = static_cast<ui::Alert*>(rig.modals.top());
    rig.stage.layout();
    rig.stage.tap(uitest::centre(alert->buttonRect(1)));
    rig.run(1000);
    CHECK(st::installed().empty());
    CHECK(sys::findApp("example.counter") == nullptr);
    CHECK(!home.layout().find("example.counter", page, slot));
    std::ifstream saved(rig.root + "/data/home.json");
    std::stringstream text;
    text << saved.rdbuf();
    CHECK(text.str().find("example.counter") == std::string::npos);
}

// A row shows the app's icon from the catalog, and its capsule installs it
// without leaving the list. The icon is fetched once, however often the list
// is rebuilt while the app installs.
TEST(store_app_rows_show_the_icon_and_install_from_the_capsule) {
    Rig rig;
    rig.open();
    const ui::Row* counter = rig.row("Counter");
    CHECK(counter != nullptr);
    if (counter == nullptr) return;
    CHECK(counter->appIcon);
    CHECK_EQ(counter->subtitle, std::string("1.0.0 · 3 KB"));
    CHECK(counter->icon != nullptr);
    if (counter->icon == nullptr) return;
    std::string pbm = fixture("files/" + std::string(kCounterIcon));
    std::string_view bits = core::appIconBits(pbm);
    bool catalogs = std::memcmp(counter->icon->data, bits.data(), bits.size()) == 0;  // the bits of the catalog's icon.pbm
    CHECK(catalogs);
    const gfx::Bitmap* icon = counter->icon;
    CHECK_EQ(rig.fetched(kCounterIcon), 1);

    CHECK(rig.tapCapsule("Counter"));
    rig.run(1000);
    CHECK_EQ(rig.nav.depth(), 1u);
    CHECK_EQ(st::installed().size(), size_t{1});
    CHECK_EQ(rig.capsule("Counter"), std::string("Open"));
    CHECK(rig.row("Counter") != nullptr && rig.row("Counter")->icon == icon);
    CHECK_EQ(rig.fetched(kCounterIcon), 2);  // the install's own, and no other for the row
}

// While it downloads, the capsule is a ring that cancels the download.
TEST(store_app_capsule_shows_the_download_and_cancels_it) {
    Rig rig;
    rig.open();
    CHECK(rig.row("Counter") != nullptr && rig.row("Counter")->icon != nullptr);  // before the workers are held
    host::holdWorkers(true);
    CHECK(rig.tapCapsule("Counter"));
    CHECK_EQ(rig.capsule("Counter"), std::string("<ring>"));
    CHECK(rig.tapCapsule("Counter"));
    host::runHeldWorker();
    rig.run(600);
    CHECK(st::snapshot().failure == st::Failure::Cancelled);
    CHECK(st::installed().empty());
    CHECK_EQ(rig.capsule("Counter"), std::string("Get"));
}

// An icon that is not the catalog's is not drawn, and not fetched again
// until the list appears again.
TEST(store_app_icon_must_match_the_catalog) {
    Rig rig;
    std::string pbm = fixture("files/" + std::string(kCounterIcon));
    pbm.back() ^= 1;
    rig.replaced[kCounterIcon] = pbm;
    rig.open();
    rig.run(2000);
    CHECK(rig.row("Counter") != nullptr && rig.row("Counter")->icon == nullptr);
    CHECK_EQ(rig.fetched(kCounterIcon), 1);

    rig.replaced.clear();
    CHECK(rig.tap("Counter"));
    rig.nav.pop();
    rig.run(1000);
    CHECK_EQ(rig.fetched(kCounterIcon), 2);
    CHECK(rig.row("Counter") != nullptr && rig.row("Counter")->icon != nullptr);
}

// Without a catalog, an installed app shows the glyph of its package.
TEST(store_app_shows_the_package_glyph_without_a_catalog) {
    Rig rig;
    rig.open();
    CHECK(rig.tapCapsule("Counter"));
    rig.run(1000);
    CHECK_EQ(st::installed().size(), size_t{1});
    st::prepare();  // as after a restart: no catalog yet
    rig.online = false;
    rig.nav.push(app::store::makeRoot(), false);
    rig.run(2000);
    CHECK(rig.has("Try Again"));
    const sys::AppInfo* app = sys::findApp("example.counter");
    CHECK(app != nullptr);
    CHECK(rig.row("Counter") != nullptr && app != nullptr && rig.row("Counter")->icon == app->glyph);
    CHECK_EQ(rig.capsule("Counter"), std::string("Open"));
}

// One fetch at a time; an icon keeps its place as others come, and goes when
// the catalog no longer has it.
TEST(store_icons_fetch_one_at_a_time_and_stay_in_place) {
    Rig rig;
    rig.run(2000);  // joined
    st::Catalog catalog;
    std::string error;
    CHECK(st::parseCatalog(fixture("catalog.json"), catalog, error));
    if (catalog.apps.empty()) return;
    st::Listing counter = catalog.apps[0];
    st::Listing other = counter;
    other.id = "example.other";
    std::string pbm = "P4\n30 30\n" + std::string(core::kAppIconBitsBytes, '\x0F');
    rig.replaced["example.other-1.0.0-icon.pbm"] = pbm;
    core::Sha256 sha;
    sha.update(pbm.data(), pbm.size());
    other.files[st::kIconFile].sha256 = sha.finish();

    app::store::StoreIcons& icons = app::store::icons();
    icons.want(counter);
    icons.want(other);
    CHECK_EQ(rig.requests.size(), size_t{1});
    rig.run(100);
    const gfx::Bitmap* first = icons.find(counter);
    CHECK(first != nullptr);
    CHECK(icons.find(other) == nullptr);
    icons.want(other);
    rig.run(100);
    CHECK(icons.find(other) != nullptr);
    CHECK(icons.find(counter) == first);

    st::Catalog later;
    later.apps = {other};
    icons.keepOnly(later);
    CHECK(icons.find(counter) == nullptr);
    CHECK(icons.find(other) != nullptr);
    CHECK_EQ(rig.requests.size(), size_t{2});
}

TEST(store_app_offers_to_try_again_when_offline) {
    Rig rig;
    rig.online = false;
    rig.open();
    CHECK(!rig.has("Counter"));
    CHECK(rig.has("Try Again"));
    rig.online = true;
    CHECK(rig.tap("Try Again"));
    rig.run(1000);
    CHECK(rig.has("Counter"));
    CHECK(rig.has("Check Again"));
}

TEST(store_app_cancels_a_check_that_hangs) {
    Rig rig;
    host::holdWorkers(true);  // the refresh waits as it would with no answer from the network
    rig.open();
    CHECK(rig.has("Checking…"));
    CHECK(rig.tap("Cancel"));
    host::runHeldWorker();
    rig.run(600);
    CHECK(st::snapshot().failure == st::Failure::Cancelled);
    CHECK(rig.has("Try Again"));
}

TEST(store_app_keeps_an_app_page_through_its_route) {
    Rig rig;
    rig.open();
    CHECK(rig.tap("Counter"));
    std::string route = app::store::route(rig.nav);
    CHECK_EQ(route, std::string("app/example.counter"));
    rig.nav.popToRoot(false);
    CHECK_EQ(app::store::route(rig.nav), std::string(""));
    app::store::openRoute(rig.nav, route.c_str());
    rig.run(600);
    CHECK_EQ(rig.nav.depth(), 2u);
    CHECK(rig.has("Install"));
    app::store::openRoute(rig.nav, "app/");  // no id: left where it is
    CHECK_EQ(rig.nav.depth(), 2u);
}

TEST(assistant_lists_installs_and_removes_store_apps) {
    Rig rig;
    svc::mcp::addDeviceTools();
    auto call = [](const char* tool, const std::string& id = {}) {
        core::Json params = core::Json::object().set("name", tool);
        if (!id.empty()) params.set("arguments", core::Json::object().set("id", id));
        core::Json request = core::Json::object();
        request.set("jsonrpc", "2.0").set("id", 1).set("method", "tools/call").set("params", params);
        const core::Json response = svc::mcp::handle(request);
        const core::Json& result = response["result"];
        return (result["isError"].asBool() ? "!" : "") + result["content"][0]["text"].asString();
    };
    CHECK(call("self.store.install", "example.counter").starts_with("!Call self.store.list"));
    rig.online = false;
    CHECK(call("self.store.list").starts_with("!The store's list is being fetched"));
    CHECK(call("self.store.list").find("the last try failed") != std::string::npos);
    rig.online = true;
    core::Json list = core::Json::parse(call("self.store.list"));
    CHECK_EQ(list["apps"][0]["id"].asString(), std::string("example.counter"));
    CHECK(list["apps"][0]["installed_version"].isNull());

    CHECK(call("self.store.install", "example.nothing").starts_with("!The store has no app"));
    CHECK(call("self.store.install", "example.counter").starts_with("Installing Counter"));
    rig.run(600);
    CHECK_EQ(st::installed().size(), size_t{1});
    CHECK(call("self.store.install", "example.counter").find("installed already") != std::string::npos);
    CHECK_EQ(core::Json::parse(call("self.store.list"))["apps"][0]["installed_version"].asString(), std::string("1.0.0"));

    std::string shown;
    svc::mcp::addScreenTool({}, 0, [&](const std::string& app, const std::string& route) { shown = app + " " + route; });
    CHECK_EQ(call("self.store.show", "example.counter"), std::string("Opened"));
    sys::runPending();
    CHECK_EQ(shown, std::string("store app/example.counter"));
    CHECK(call("self.store.show", "example.nothing").starts_with("!The store has no app"));

    CHECK(call("self.store.remove", "example.counter").starts_with("Removing"));
    rig.run(600);
    CHECK(st::installed().empty());
    CHECK(call("self.store.remove", "example.counter").starts_with("!No app"));
}
