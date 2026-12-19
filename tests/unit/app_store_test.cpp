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

#include "apps/store/app_header.h"
#include "apps/store/store_app.h"
#include "apps/store/store_icons.h"
#include "core/app_manifest.h"
#include "core/l10n.h"
#include "core/sha256.h"
#include "gfx/canvas.h"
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
constexpr const char* kCounterDetails = "example.counter-1.0.0-details.json";

struct Rig {
    std::string root;
    bool online = true;
    std::string release;  // the fixture directory of catalog.json, catalog.sig and the files it has, "" for the top one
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
                               : name.starts_with("catalog.") ? fixture(release.empty() ? name : release + "/" + name)
                               : !release.empty() && !fixture(release + "/" + name).empty() ? fixture(release + "/" + name)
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
    // The header of the app's page on top, or null.
    app::store::AppHeader* header() {
        ui::View* view = page() != nullptr && rig_depth() == 2 ? page()->list().header() : nullptr;
        return static_cast<app::store::AppHeader*>(view);
    }
    size_t rig_depth() const { return nav.depth(); }
    // The page's main action, as capsule() names a row's.
    std::string action() {
        app::store::AppHeader* top = header();
        if (top == nullptr) return "<no page>";
        const ui::Accessory& a = top->content().action;
        switch (a.kind) {
            case ui::Accessory::Kind::Button: return a.title + (a.onTap ? "" : " (off)");
            case ui::Accessory::Kind::Progress: return "<ring>";
            case ui::Accessory::Kind::Spinner: return "<spinner>";
            default: return "";
        }
    }
    bool tapAction() {
        app::store::AppHeader* top = header();
        if (top == nullptr || top->actionView() == nullptr) return false;
        page()->scroll().reveal(0, 1, false);
        stage.layout();
        stage.tap(uitest::centre(top->actionView()->screenFrame()));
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
    CHECK_EQ(rig.action(), std::string("Get"));
    CHECK(!rig.has("Remove App"));
    CHECK(rig.tapAction());
    CHECK_EQ(st::installed().size(), size_t{1});
    CHECK_EQ(rig.action(), std::string("Open"));
    CHECK(rig.has("Remove App"));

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
    CHECK_EQ(rig.action(), std::string("Get"));
    CHECK(!rig.has("Remove App"));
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
    CHECK(rig.tapAction());
    rig.run(1000);
    CHECK(sys::findApp("example.counter") != nullptr);
    int page = 0, slot = 0;
    CHECK(home.homeLayout().find("example.counter", page, slot));

    CHECK(rig.tap("Remove App"));
    CHECK_EQ(rig.modals.count(), 1u);
    if (rig.modals.count() != 1) return;
    auto* alert = static_cast<ui::Alert*>(rig.modals.top());
    rig.stage.layout();
    rig.stage.tap(uitest::centre(alert->buttonRect(1)));
    rig.run(1000);
    CHECK(st::installed().empty());
    CHECK(sys::findApp("example.counter") == nullptr);
    CHECK(!home.homeLayout().find("example.counter", page, slot));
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
    CHECK_EQ(rig.capsule("Counter"), std::string("<spinner>"));  // at once: a connection can take seconds to end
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

// With icons.bin in the catalog the list fetches it once, and each row takes
// its own icon from it; no icon is fetched on its own.
TEST(store_app_rows_take_their_icons_from_icons_bin) {
    Rig rig;
    rig.release = "icons";
    rig.open();
    const std::string notesIcon = "example.notes-1.0.0-icon.pbm";
    for (const auto& [title, file] : {std::pair<std::string, std::string>{"Counter", "files/" + std::string(kCounterIcon)},
                                      {"Notes", "icons/" + notesIcon}}) {
        const ui::Row* row = rig.row(title);
        CHECK(row != nullptr && row->icon != nullptr);
        if (row == nullptr || row->icon == nullptr) continue;
        std::string pbm = fixture(file);
        std::string_view bits = core::appIconBits(pbm);
        bool same = std::memcmp(row->icon->data, bits.data(), bits.size()) == 0;
        CHECK(same);
    }
    CHECK(rig.row("Counter") != nullptr && rig.row("Notes") != nullptr &&
          rig.row("Counter")->icon != rig.row("Notes")->icon);
    CHECK_EQ(rig.fetched("icons.bin"), 1);
    CHECK_EQ(rig.fetched(kCounterIcon), 0);
    CHECK_EQ(rig.fetched(notesIcon), 0);

    // Opened again, the list has them all and fetches nothing.
    CHECK(rig.tap("Counter"));
    rig.nav.pop(false);
    rig.run(1000);
    CHECK_EQ(rig.fetched("icons.bin"), 1);
}

// An icons.bin that does not match the catalog gives no icon: each row
// fetches its own, as with a catalog without icons.bin.
TEST(store_app_rows_fetch_each_icon_when_icons_bin_fails) {
    Rig rig;
    rig.release = "icons";
    std::string bundle = fixture("icons/icons.bin");
    bundle[bundle.size() / 2] ^= 1;
    rig.replaced["icons.bin"] = bundle;
    rig.open();
    rig.run(1000);
    CHECK_EQ(rig.fetched("icons.bin"), 1);
    CHECK_EQ(rig.fetched(kCounterIcon), 1);
    CHECK_EQ(rig.fetched("example.notes-1.0.0-icon.pbm"), 1);
    CHECK(rig.row("Counter") != nullptr && rig.row("Counter")->icon != nullptr);
    CHECK(rig.row("Notes") != nullptr && rig.row("Notes")->icon != nullptr);
}

// An icons.bin that comes after the store has moved to another catalog gives
// no icon, since they would take the slots of the new catalog's; the next
// wantAll() fetches it again.
TEST(store_icons_drop_an_icons_bin_of_a_catalog_gone) {
    Rig rig;
    rig.release = "icons";
    rig.run(2000);  // joined
    st::Catalog catalog;
    std::string error;
    CHECK(st::parseCatalog(fixture("icons/catalog.json"), catalog, error));
    if (catalog.apps.empty()) return;
    app::store::StoreIcons& icons = app::store::icons();
    host::holdWorkers(true);
    icons.wantAll(catalog);
    icons.keepOnly({});
    host::runHeldWorker();
    host::holdWorkers(false);
    rig.run(100);
    CHECK_EQ(rig.fetched("icons.bin"), 1);
    CHECK(icons.find(catalog.apps[0]) == nullptr);

    icons.keepOnly(catalog);
    icons.wantAll(catalog);
    rig.run(100);
    CHECK_EQ(rig.fetched("icons.bin"), 2);
    CHECK(icons.find(catalog.apps[0]) != nullptr && icons.find(catalog.apps[1]) != nullptr);
}

// The segment at `index` of the categories under the search field, of `count`.
core::Point segment(Rig& rig, int index, int count) {
    core::Rect top = rig.page()->list().header()->screenFrame();
    int width = top.w - 2 * ui::metrics::kScreenMargin;
    return {top.x + ui::metrics::kScreenMargin + width * (2 * index + 1) / (2 * count),
            top.y + 4 + ui::metrics::kTextFieldHeight + 8 + ui::metrics::kSegmentedHeight / 2};
}

// Types `keys` (lower-case letters) into the text entry the search field
// raises, and returns.
void search(Rig& rig, const std::string& keys) {
    core::Rect top = rig.page()->list().header()->screenFrame();
    rig.stage.tap({top.midX(), top.y + 4 + ui::metrics::kTextFieldHeight / 2});
    rig.run(600);
    CHECK_EQ(rig.modals.count(), size_t{1});
    for (char key : keys) {
        // The keyboard's rows of letters (as app_weather_test taps them).
        static const std::string kRows[] = {"qwertyuiop", "asdfghjkl", "zxcvbnm"};
        for (int row = 0; row < 3; ++row) {
            size_t at = kRows[row].find(key);
            if (at != std::string::npos) rig.stage.tap({20 + 20 * row + 40 * static_cast<int>(at), 138 + 44 * row});
        }
    }
    rig.stage.tap({350, 270});  // return
    rig.run(600);
    CHECK_EQ(rig.modals.count(), size_t{0});
}

// The categories the catalog uses are segments under the search field: one
// shows its apps alone, All every app.
TEST(store_app_shows_a_category_at_a_time) {
    Rig rig;
    rig.release = "categories";
    rig.open();
    CHECK(rig.has("Counter") && rig.has("Notes"));
    ui::View* top = rig.page()->list().header();
    CHECK(top != nullptr);
    if (top == nullptr) return;
    const int withSegments = top->frame.h;
    rig.stage.tap(segment(rig, 2, 3));  // All, Tools, Work
    rig.run(600);
    CHECK(rig.has("Notes") && !rig.has("Counter"));
    rig.stage.tap(segment(rig, 1, 3));
    rig.run(600);
    CHECK(rig.has("Counter") && !rig.has("Notes"));
    rig.stage.tap(segment(rig, 0, 3));
    rig.run(600);
    CHECK(rig.has("Counter") && rig.has("Notes"));

    // A newer catalog with other categories (notes is a game in
    // tests/fixtures/store/categories/games): the segments follow, at the
    // same height.
    rig.release = "categories/games";
    CHECK(rig.tap("Check Again"));
    rig.run(1000);
    CHECK_EQ(st::snapshot().catalog.serial, int64_t{6001});
    CHECK_EQ(top->frame.h, withSegments);
    rig.stage.tap(segment(rig, 2, 3));  // All, Tools, Games
    rig.run(600);
    CHECK(rig.has("Notes") && !rig.has("Counter"));

    // A catalog without categories has no segments.
    Rig plain;
    plain.open();
    CHECK(plain.page()->list().header() != nullptr);
    CHECK_EQ(plain.page()->list().header()->frame.h + 8 + ui::metrics::kSegmentedHeight, withSegments);
}

// The search field finds apps by either name, letters in either case, within
// the category shown; none found says so.
TEST(store_app_searches_the_catalog_by_name) {
    Rig rig;
    rig.release = "categories";
    rig.open();
    search(rig, "no");
    CHECK(rig.has("Notes") && !rig.has("Counter"));
    rig.stage.tap(segment(rig, 1, 3));  // Tools
    rig.run(600);
    CHECK(rig.has("No Apps Found") && !rig.has("Notes"));
    rig.stage.tap(segment(rig, 0, 3));
    rig.run(600);
    CHECK(rig.has("Notes"));
    search(rig, "unt");  // the field starts with "no": "nount"
    CHECK(rig.has("No Apps Found") && !rig.has("Counter"));
}

// With a catalog that gives them, a row's second line is the subtitle, and the
// app's page shows its facts and, fetched as the page opens, what is new and
// the description. They are fetched again each time it opens.
TEST(store_app_page_shows_the_subtitle_facts_and_details) {
    Rig rig;
    rig.release = "details";
    rig.open();
    const ui::Row* counter = rig.row("Counter");
    CHECK(counter != nullptr && counter->subtitle == "Tap to count");
    CHECK_EQ(rig.fetched(kCounterDetails), 0);

    CHECK(rig.tap("Counter"));
    app::store::AppHeader* header = rig.header();
    CHECK(header != nullptr);
    if (header == nullptr) return;
    const app::store::AppHeader::Content& top = header->content();
    CHECK_EQ(top.name, std::string("Counter"));
    CHECK_EQ(top.subtitle, std::string("Tap to count"));
    CHECK(top.icon != nullptr);
    CHECK_EQ(top.facts[0].second, std::string("1.0.0"));
    CHECK_EQ(top.facts[1].second, std::string("3 KB"));
    CHECK_EQ(top.facts[2].second, std::string("example"));
    CHECK_EQ(top.whatsNewVersion, std::string("Version 1.0.0"));
    CHECK_EQ(std::string(top.whatsNew), std::string("The first version."));
    CHECK(top.description.starts_with("The smallest example app"));
    CHECK(top.status.empty());
    CHECK_EQ(rig.fetched(kCounterDetails), 1);
    // The texts are the header's top part; the list's sections come after them.
    CHECK(rig.page()->list().rowCount() == 0 || rig.page()->list().rowFrame(0).y >= header->frame.bottom());

    rig.nav.pop(false);
    rig.run(600);
    CHECK(rig.tap("Counter"));
    CHECK_EQ(rig.fetched(kCounterDetails), 2);
}

// Details that are not the catalog's are not shown: the page says so.
TEST(store_app_page_says_when_the_details_cannot_be_loaded) {
    Rig rig;
    rig.release = "details";
    std::string file = fixture("files/" + std::string(kCounterDetails));
    file[file.size() / 2] ^= 1;
    rig.replaced[kCounterDetails] = file;
    rig.open();
    CHECK(rig.tap("Counter"));
    app::store::AppHeader* header = rig.header();
    CHECK(header != nullptr);
    if (header == nullptr) return;
    CHECK_EQ(header->content().status, std::string("The description cannot be loaded."));
    CHECK(header->content().description.empty());
    CHECK_EQ(rig.action(), std::string("Get"));
}

// A catalog from before subtitles and details: the row shows the version and
// size, and the page asks for nothing more.
TEST(store_app_page_of_a_catalog_without_details) {
    Rig rig;
    rig.open();
    CHECK(rig.row("Counter") != nullptr && rig.row("Counter")->subtitle == "1.0.0 · 3 KB");
    CHECK(rig.tap("Counter"));
    app::store::AppHeader* header = rig.header();
    CHECK(header != nullptr);
    if (header == nullptr) return;
    CHECK(header->content().subtitle.empty());
    CHECK(header->content().status.empty());
    CHECK(header->content().description.empty());
    CHECK_EQ(header->content().facts[0].second, std::string("1.0.0"));
    CHECK_EQ(rig.fetched(kCounterDetails), 0);
}

// The download's ring on the page cancels it, as the row's does.
TEST(store_app_page_action_shows_the_download_and_cancels_it) {
    Rig rig;
    rig.open();
    CHECK(rig.tap("Counter"));
    host::holdWorkers(true);
    CHECK(rig.tapAction());
    CHECK_EQ(rig.action(), std::string("<ring>"));
    CHECK(rig.tapAction());
    host::runHeldWorker();
    rig.run(600);
    CHECK(st::snapshot().failure == st::Failure::Cancelled);
    CHECK(st::installed().empty());
    CHECK_EQ(rig.action(), std::string("Get"));
    CHECK_EQ(rig.header() != nullptr ? rig.header()->content().note : "", std::string("Cancelled."));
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
    CHECK(rig.has("Cancelling…") && !rig.has("Cancel"));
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
    CHECK_EQ(rig.action(), std::string("Get"));
    app::store::openRoute(rig.nav, "app/");  // no id: left where it is
    CHECK_EQ(rig.nav.depth(), 2u);
}

// A tool's reply text, with "!" before an error's.
static std::string call(const char* tool, const std::string& id = {}, bool preview = false) {
    core::Json params = core::Json::object().set("name", tool);
    core::Json args = core::Json::object().set("id", id);
    if (preview) args.set("preview", true);
    if (!id.empty()) params.set("arguments", args);
    core::Json request = core::Json::object();
    request.set("jsonrpc", "2.0").set("id", 1).set("method", "tools/call").set("params", params);
    const core::Json response = svc::mcp::handle(request);
    const core::Json& result = response["result"];
    return (result["isError"].asBool() ? "!" : "") + result["content"][0]["text"].asString();
}

TEST(assistant_lists_installs_and_removes_store_apps) {
    Rig rig;
    svc::mcp::addDeviceTools();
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
    // This catalog lists no details for it, so no screenshots: the page, and the reply says so.
    CHECK(call("self.store.show", "example.counter", true).find("no screenshots") != std::string::npos);
    sys::runPending();
    CHECK_EQ(shown, std::string("store app/example.counter"));
    CHECK(call("self.store.show", "example.nothing").starts_with("!The store has no app"));

    CHECK(call("self.store.remove", "example.counter").starts_with("Removing"));
    rig.run(600);
    CHECK(st::installed().empty());
    CHECK(call("self.store.remove", "example.counter").starts_with("!No app"));
}


// The assistant's list carries the subtitle when the catalog gives one.
TEST(assistant_store_list_has_the_subtitle) {
    Rig rig;
    rig.release = "details";
    svc::mcp::addDeviceTools();
    core::Json request = core::Json::object();
    request.set("jsonrpc", "2.0").set("id", 1).set("method", "tools/call")
        .set("params", core::Json::object().set("name", "self.store.list"));
    std::string text = svc::mcp::handle(request)["result"]["content"][0]["text"].asString();
    if (text.starts_with("The store's list is being fetched")) {
        rig.run(600);
        text = svc::mcp::handle(request)["result"]["content"][0]["text"].asString();
    }
    core::Json list = core::Json::parse(text);
    CHECK_EQ(list["apps"][0]["subtitle_en"].asString(), std::string("Tap to count"));
    CHECK_EQ(list["apps"][0]["subtitle_zh"].asString(), std::string("点一下加一"));
}

// A page closed while its details are on the way leaves that one fetch; the
// page opened again takes what it brings and queues none of its own.
TEST(store_app_page_fetches_one_details_file_at_a_time) {
    Rig rig;
    rig.release = "details";
    rig.open();
    host::holdWorkers(true);
    for (int i = 0; i < 3; ++i) {
        CHECK(rig.tap("Counter"));
        rig.nav.pop(false);
        rig.run(100);
    }
    CHECK(rig.tap("Counter"));
    CHECK_EQ(rig.fetched(kCounterDetails), 0);  // held: none has run yet
    host::runHeldWorker();
    rig.run(200);
    CHECK_EQ(rig.fetched(kCounterDetails), 1);
    CHECK(rig.header() != nullptr && rig.header()->content().status.empty());  // the open page took that one
    rig.run(600);
    CHECK_EQ(host::heldWorkers(), size_t{0});  // nothing queued for the closed pages, or again for the open one
    CHECK_EQ(rig.fetched(kCounterDetails), 1);
}

// When that fetch of a closed page fails, the page open now asks for its own.
TEST(store_app_page_fetches_its_own_details_when_an_earlier_fetch_failed) {
    Rig rig;
    rig.release = "details";
    rig.open();
    host::holdWorkers(true);
    CHECK(rig.tap("Counter"));
    rig.nav.pop(false);
    rig.run(100);
    CHECK(rig.tap("Counter"));
    rig.replaced[kCounterDetails] = "";  // 404
    host::runHeldWorker();
    rig.run(200);
    CHECK_EQ(host::heldWorkers(), size_t{1});
    rig.replaced.erase(kCounterDetails);
    host::runHeldWorker();
    rig.run(600);
    CHECK_EQ(rig.fetched(kCounterDetails), 2);
    CHECK(rig.header() != nullptr && rig.header()->content().description.starts_with("The smallest example app"));
}

// A press on the page's action that becomes another action before release
// (Open turning into Update as a check brings a newer version) runs neither;
// one that stays the same action survives the reload.
TEST(store_app_page_action_press_does_not_run_a_changed_action) {
    app::store::AppHeader header;
    uitest::Stage stage;
    stage.root.add(&header);
    std::string log;
    auto content = [&](const char* title) {
        app::store::AppHeader::Content c;
        c.action = ui::Accessory::button(title, true, [&log, title] { log += title; });
        return c;
    };
    header.set(content("Open"));
    header.frame = {0, 0, 400, header.heightFor(400)};
    stage.layout();
    core::Point at = uitest::centre(header.actionView()->screenFrame());
    stage.finger.down(at.x, at.y);
    header.set(content("Open"));
    stage.layout();
    stage.finger.up();
    CHECK_EQ(log, std::string("Open"));

    log.clear();
    stage.finger.down(at.x, at.y);
    header.set(content("Update"));
    stage.layout();
    stage.finger.up();
    CHECK_EQ(log, std::string(""));
}

namespace {

constexpr const char* kCounterShots[] = {"example.counter-1.0.0-shot-1.pbm", "example.counter-1.0.0-shot-2.pbm"};

// Pixels of the screen above the page dots' plate that differ from the
// screenshot in tests/fixtures/store/shots/.
int differsFrom(Rig& rig, const char* shot) {
    gfx::Canvas canvas(400, 300);
    rig.stage.root.render(canvas);
    std::string pbm = fixture(std::string("shots/") + shot);
    std::string_view bits = core::pbmBits(pbm, 400, 300);
    if (bits.empty()) return -1;
    int differs = 0;
    for (int y = 0; y < 260; ++y) {
        for (int x = 0; x < 400; ++x) {
            bool ink = static_cast<uint8_t>(bits[y * 50 + x / 8]) & (0x80 >> (x % 8));
            differs += canvas.get(x, y) != ink;
        }
    }
    return differs;
}

}  // namespace

// The details list two screenshots: the page has a Preview row, which shows
// them full screen, a page each, fetched while it shows, kept until it closes
// and fetched again when it is opened again.
TEST(store_app_page_previews_the_screenshots) {
    Rig rig;
    rig.release = "shots";
    rig.open();
    CHECK(rig.tap("Counter"));
    rig.run(600);
    CHECK(rig.tap("Preview"));
    rig.run(600);
    CHECK_EQ(rig.nav.depth(), size_t{3});
    CHECK(rig.nav.top() != nullptr && rig.nav.top()->navBarHidden);
    CHECK_EQ(app::store::route(rig.nav), std::string("app/example.counter/preview"));
    CHECK_EQ(rig.fetched(kCounterShots[0]), 1);
    CHECK_EQ(rig.fetched(kCounterShots[1]), 1);
    auto first = std::find(rig.requests.begin(), rig.requests.end(), kCounterShots[0]);
    CHECK(first != rig.requests.end() && first + 1 != rig.requests.end() && *(first + 1) == kCounterShots[1]);
    CHECK_EQ(differsFrom(rig, kCounterShots[0]), 0);

    // A back swipe given up keeps them: none is fetched again.
    CHECK(rig.nav.beginBackSwipe());
    rig.nav.updateBackSwipe(40);
    rig.nav.cancelBackSwipe();
    rig.run(600);
    CHECK_EQ(rig.nav.depth(), size_t{3});
    CHECK_EQ(differsFrom(rig, kCounterShots[0]), 0);
    CHECK_EQ(rig.fetched(kCounterShots[0]), 1);
    CHECK_EQ(rig.fetched(kCounterShots[1]), 1);

    rig.stage.drag(300, 150, -240, 0);
    rig.run(800);
    CHECK_EQ(differsFrom(rig, kCounterShots[1]), 0);

    // A tap brings the bars and Back; another takes them away.
    rig.stage.tap(200, 150);
    rig.run(300);
    CHECK(!rig.nav.top()->navBarHidden);
    rig.stage.tap(200, 150);
    rig.run(300);
    CHECK(rig.nav.top()->navBarHidden);

    rig.nav.pop(false);
    rig.run(100);
    CHECK(rig.tap("Preview"));
    rig.run(600);
    CHECK_EQ(rig.fetched(kCounterShots[0]), 2);
    CHECK_EQ(differsFrom(rig, kCounterShots[0]), 0);
}

// Details without screenshots: no Preview row.
TEST(store_app_page_without_screenshots_has_no_preview) {
    Rig rig;
    rig.release = "details";
    rig.open();
    CHECK(rig.tap("Counter"));
    rig.run(600);
    CHECK(rig.header() != nullptr && !rig.header()->content().description.empty());
    CHECK(!rig.has("Preview"));
}

// The preview's route opens the page and, once the details come, the preview
// over it at the first screenshot; without screenshots the page stays.
TEST(store_app_keeps_a_preview_through_its_route) {
    Rig rig;
    rig.release = "shots";
    rig.open();
    app::store::openRoute(rig.nav, "app/example.counter/preview");
    rig.run(600);
    CHECK_EQ(rig.nav.depth(), size_t{3});
    CHECK_EQ(app::store::route(rig.nav), std::string("app/example.counter/preview"));
    CHECK_EQ(differsFrom(rig, kCounterShots[0]), 0);
    rig.nav.pop(false);
    rig.run(600);
    CHECK_EQ(rig.nav.depth(), size_t{2});  // the page does not open it again
    app::store::openRoute(rig.nav, "app//preview");  // no id: left where it is
    CHECK_EQ(rig.nav.depth(), size_t{2});

    Rig plain;
    plain.release = "details";
    plain.open();
    app::store::openRoute(plain.nav, "app/example.counter/preview");
    plain.run(600);
    CHECK_EQ(plain.nav.depth(), size_t{2});
    CHECK_EQ(app::store::route(plain.nav), std::string("app/example.counter"));
}

// The assistant is told what a preview it asked for will do: the catalog says
// whether the app has details, and only they say whether it has screenshots.
TEST(assistant_show_with_preview_says_the_screenshots_follow) {
    Rig rig;
    rig.release = "shots";
    svc::mcp::addDeviceTools();
    rig.run(2000);  // joined
    call("self.store.list");
    std::string shown;
    svc::mcp::addScreenTool({}, 0, [&](const std::string& app, const std::string& route) { shown = app + " " + route; });
    CHECK(call("self.store.show", "example.counter", true).find("screenshots follow") != std::string::npos);
    sys::runPending();
    CHECK_EQ(shown, std::string("store app/example.counter/preview"));
}

// The details can take minutes on a stalled link. A touch on the page in
// between means the user has gone on with it: the preview no longer opens.
TEST(store_app_preview_route_gives_way_to_a_touch_on_the_page) {
    Rig rig;
    rig.release = "shots";
    rig.open();
    host::holdWorkers(true);
    app::store::openRoute(rig.nav, "app/example.counter/preview");
    rig.run(100);
    CHECK_EQ(host::heldWorkers(), size_t{1});  // the details, on their way
    rig.stage.tap(200, 280);  // below the page's rows
    host::runHeldWorker();
    host::holdWorkers(false);
    rig.run(600);
    CHECK_EQ(rig.nav.depth(), size_t{2});
    CHECK(rig.has("Preview"));  // the details came, and the row opens it as ever
    CHECK(rig.tap("Preview"));
    rig.run(600);
    CHECK_EQ(rig.nav.depth(), size_t{3});
}

// A preview closed while a screenshot is on its way leaves that one fetch; the
// preview opened again takes what it brings and queues none of its own, and a
// screenshot that cannot be had is said to be so.
TEST(store_app_preview_fetches_one_screenshot_at_a_time) {
    Rig rig;
    rig.release = "shots";
    rig.open();
    CHECK(rig.tap("Counter"));
    rig.run(600);
    host::holdWorkers(true);
    for (int i = 0; i < 3; ++i) {
        CHECK(rig.tap("Preview"));
        rig.nav.pop(false);
        rig.run(100);
    }
    CHECK(rig.tap("Preview"));
    CHECK_EQ(host::heldWorkers(), size_t{1});
    rig.replaced[kCounterShots[1]] = "";  // 404
    host::runHeldWorker();
    rig.run(100);
    CHECK_EQ(differsFrom(rig, kCounterShots[0]), 0);
    CHECK_EQ(host::heldWorkers(), size_t{1});  // the second, asked for once the first ended
    host::runHeldWorker();
    rig.run(100);
    CHECK_EQ(host::heldWorkers(), size_t{0});  // one attempt each while it shows
    CHECK_EQ(rig.fetched(kCounterShots[0]), 1);
    CHECK_EQ(rig.fetched(kCounterShots[1]), 1);
    rig.stage.drag(300, 150, -240, 0);
    rig.run(800);
    CHECK(differsFrom(rig, kCounterShots[1]) > 0);  // "This screenshot cannot be loaded."
}

// When that fetch of a closed preview fails, the preview open now asks for
// its own instead of saying the screenshot cannot be loaded.
TEST(store_app_preview_fetches_its_own_screenshot_when_an_earlier_fetch_failed) {
    Rig rig;
    rig.release = "shots";
    rig.open();
    CHECK(rig.tap("Counter"));
    rig.run(600);
    host::holdWorkers(true);
    CHECK(rig.tap("Preview"));
    rig.nav.pop(false);
    rig.run(100);
    CHECK(rig.tap("Preview"));
    rig.replaced[kCounterShots[0]] = "";  // 404
    host::runHeldWorker();
    rig.run(100);
    rig.replaced.erase(kCounterShots[0]);
    CHECK_EQ(host::heldWorkers(), size_t{1});
    host::runHeldWorker();
    rig.run(100);
    CHECK_EQ(rig.fetched(kCounterShots[0]), 2);
    CHECK_EQ(differsFrom(rig, kCounterShots[0]), 0);
}
