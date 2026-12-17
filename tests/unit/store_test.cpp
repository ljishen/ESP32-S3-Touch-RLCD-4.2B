#include <stdlib.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#include "core/app_manifest.h"
#include "core/json.h"
#include "core/sha256.h"
#include "hal/hal.h"
#include "platform/host/host.h"
#include "svc/network.h"
#include "svc/settings.h"
#include "svc/store.h"
#include "svc/store_catalog.h"
#include "sys/app.h"
#include "sys/runtime.h"
#include "wasm/package.h"
#include "test.h"

namespace store = svc::store;

namespace {

// tests/fixtures/store: a catalog tools/store_publish.py made from
// sdk/examples/counter with serial 1000 and one revoked version, signed with
// the firmware's online key (catalog.sig), its backup key (catalog.backup.sig)
// and a key the firmware does not know (catalog.stranger.sig). The real keys on
// purpose: verifySignature knows no others. Serial 1000 is older than any
// catalog published, so a device that has fetched one refuses this.
std::string fixture(const std::string& name) {
    std::string here = __FILE__;
    std::ifstream file(here.substr(0, here.rfind('/')) + "/../fixtures/store/" + name, std::ios::binary);
    CHECK(file.good());
    std::stringstream text;
    text << file.rdbuf();
    return text.str();
}

// The fixture with one member changed, as JSON text.
std::string catalogWith(const std::string& from, const std::string& to) {
    std::string text = fixture("catalog.json");
    size_t at = text.find(from);
    CHECK(at != std::string::npos);
    return text.replace(at, from.size(), to);
}

}  // namespace

TEST(store_catalog_signature_is_checked_against_both_keys) {
    const std::string text = fixture("catalog.json");
    CHECK(store::verifySignature(text, fixture("catalog.sig")));
    CHECK(store::verifySignature(text, fixture("catalog.backup.sig")));
    CHECK(!store::verifySignature(text, fixture("catalog.stranger.sig")));
    // One byte changed, in the text or in the signature.
    std::string changed = text;
    changed[changed.find("1000")] = '2';
    CHECK(!store::verifySignature(changed, fixture("catalog.sig")));
    std::string signature = fixture("catalog.sig");
    signature[10] ^= 1;
    CHECK(!store::verifySignature(text, signature));
    CHECK(!store::verifySignature(text, fixture("catalog.sig").substr(0, 63)));
    CHECK(!store::verifySignature(text, ""));
}

TEST(store_catalog_is_parsed) {
    store::Catalog catalog;
    std::string error;
    CHECK(store::parseCatalog(fixture("catalog.json"), catalog, error));
    CHECK_EQ(catalog.serial, int64_t{1000});
    CHECK_EQ(catalog.apps.size(), size_t{1});
    const store::Listing* counter = catalog.find("example.counter");
    CHECK(counter != nullptr);
    CHECK_EQ(counter->version, std::string("1.0.0"));
    CHECK_EQ(counter->api, 1);
    CHECK_EQ(counter->nameZh, std::string("计数器"));
    CHECK_EQ(counter->nameEn, std::string("Counter"));
    CHECK_EQ(counter->files[0].size, uint32_t{102});  // manifest.json
    CHECK_EQ(counter->bytes(), uint32_t{102 + 129 + 1990});
    CHECK_EQ(int(counter->files[2].sha256[0]), 0xa7);  // app.wasm: a758a9...
    CHECK(catalog.isRevoked("example.old", "1.0.0"));
    CHECK(!catalog.isRevoked("example.old", "1.0.1"));
    CHECK(!catalog.isRevoked("example.counter", "1.0.0"));
    CHECK(catalog.find("example.other") == nullptr);
}

TEST(store_catalog_refuses_what_is_out_of_shape) {
    store::Catalog catalog;
    std::string error;
    const std::pair<const char*, const char*> bad[] = {
        {"\"format\":1", "\"format\":2"},
        {"\"serial\":1000", "\"serial\":0"},
        {"\"id\":\"example.counter\"", "\"id\":\"counter\""},           // no dot: a built-in app's
        {"\"id\":\"example.counter\"", "\"id\":\"../../nvs.x\""},       // never a path
        {"\"version\":\"1.0.0\",\"api\"", "\"version\":\"1.0\",\"api\""},
        {"\"api\":1", "\"api\":0"},
        {"\"name\":{\"zh\":\"计数器\",\"en\":\"Counter\"}", "\"name\":{\"zh\":\"计数器\"}"},
        {"\"size\":102", "\"size\":0"},
        {"\"size\":102", "\"size\":4097"},   // manifest.json over core::kMaxAppManifestBytes
        {"\"size\":1990", "\"size\":262145"},  // app.wasm over core::kMaxAppModuleBytes
        {"\"size\":129", "\"size\":1025"},    // icon.pbm over core::kMaxAppIconBytes
        {"a758a99ee7676db6d654a06ee9829c4e373035e773aa484035cf3038ce85cf3b", "a758"},
        {"a758a99ee7676db6d654a06ee9829c4e373035e773aa484035cf3038ce85cf3b",
         "A758A99EE7676DB6D654A06EE9829C4E373035E773AA484035CF3038CE85CF3B"},
        {"\"icon.pbm\"", "\"icon.png\""},
        {"\"revoked\":[{\"id\":\"example.old\"", "\"revoked\":[{\"id\":\"old\""},
    };
    for (const auto& [from, to] : bad) {
        error.clear();
        CHECK(!store::parseCatalog(catalogWith(from, to), catalog, error));
        CHECK(!error.empty());
    }
    // A listing given twice.
    std::string text = fixture("catalog.json");
    size_t start = text.find("{\"id\":\"example.counter\"");
    size_t end = text.rfind("]}");
    std::string listing = text.substr(start, end - start);
    CHECK(!store::parseCatalog(text.substr(0, end) + "," + listing + "]}", catalog, error));
    CHECK(!store::parseCatalog("not json", catalog, error));
}

TEST(store_catalog_bounds_its_lists) {
    store::Catalog catalog;
    std::string error;
    std::string revoked;
    for (size_t i = 0; i <= store::kMaxRevoked; ++i) {
        revoked += std::string(i == 0 ? "" : ",") + "{\"id\":\"example.old\",\"version\":\"1.0." + std::to_string(i) + "\"}";
    }
    CHECK(!store::parseCatalog(catalogWith("{\"id\":\"example.old\",\"version\":\"1.0.0\"}", revoked), catalog, error));

    // kMaxCatalogApps listings as the counter's with its subtitle and details,
    // with the id, the zh and en names and subtitles at their limits and a
    // category, in a catalog with icons, fit in kMaxCatalogBytes with 4 KB for
    // a revoked list; one more is refused.
    const std::string text = fixture("details/catalog.json");
    const size_t start = text.find("{\"id\":\"example.counter\"");
    const size_t end = text.rfind("]}");
    std::string listing = text.substr(start, end - start);
    auto replace = [&](const std::string& from, const std::string& to) {
        size_t at = listing.find(from);
        CHECK(at != std::string::npos);
        if (at != std::string::npos) listing.replace(at, from.size(), to);
    };
    auto repeat = [](const std::string& part, size_t times) {
        std::string out;
        for (size_t i = 0; i < times; ++i) out += part;
        return out;
    };
    replace("\"zh\":\"计数器\",\"en\":\"Counter\"", "\"zh\":\"" + repeat("计", core::kMaxAppNameBytes / 3) + "\",\"en\":\"" +
                                                    std::string(core::kMaxAppNameBytes, 'C') + "\"");
    replace("\"zh\":\"点一下加一\",\"en\":\"Tap to count\"", "\"zh\":\"" + repeat("点", store::kMaxSubtitleBytes / 3) +
                                                      "\",\"en\":\"" + std::string(store::kMaxSubtitleBytes, 'T') + "\"");
    replace("\"files\":", "\"category\":\"games\",\"files\":");
    const std::string prefix(core::kMaxAppIdLength - 4, 'x');  // and four digits
    auto withId = [&](const std::string& id) {
        std::string one = listing;
        one.replace(one.find("example.counter"), 15, id);
        return one;
    };
    std::string apps;
    for (size_t i = 0; i < store::kMaxCatalogApps; ++i) {
        apps += (i == 0 ? "" : ",") + withId("example." + prefix.substr(8) + std::to_string(1000 + i));
    }
    // With icons.bin's size and SHA-256, as the publisher adds them.
    const std::string head = text.substr(0, start - std::string("\"apps\":[").size()) +
                             "\"icons\":{\"size\":10000,\"sha256\":\"" + std::string(64, 'a') + "\"},\"apps\":[";
    const std::string full = head + apps + "]}";
    CHECK(full.size() + 4 * 1024 <= store::kMaxCatalogBytes);
    CHECK(store::parseCatalog(full, catalog, error));
    CHECK_EQ(catalog.apps.size(), store::kMaxCatalogApps);
    CHECK_EQ(catalog.apps[0].id.size(), core::kMaxAppIdLength);
    CHECK_EQ(catalog.apps[0].subtitleEn.size(), store::kMaxSubtitleBytes);
    CHECK(!store::parseCatalog(head + apps + "," + withId("example.one-more") + "]}", catalog, error));
}

// tests/fixtures/store/icons: sdk/examples/counter and a notes package with
// an icon of its own (serial 5000), with icons.bin: the catalog says where
// each icon starts in it, in the order of its "apps".
TEST(store_catalog_reads_where_each_icon_is_in_icons_bin) {
    store::Catalog catalog;
    std::string error;
    const std::string text = fixture("icons/catalog.json");
    CHECK(store::verifySignature(text, fixture("icons/catalog.sig")));
    CHECK(store::parseCatalog(text, catalog, error));
    const std::string bundle = fixture("icons/icons.bin");
    CHECK_EQ(catalog.icons.size, static_cast<uint32_t>(bundle.size()));
    const store::Listing* counter = catalog.find("example.counter");
    const store::Listing* notes = catalog.find("example.notes");
    CHECK(counter != nullptr && notes != nullptr);
    if (counter == nullptr || notes == nullptr) return;
    CHECK_EQ(counter->iconAt, uint32_t{0});
    CHECK_EQ(notes->iconAt, counter->files[store::kIconFile].size);
    CHECK(bundle.substr(notes->iconAt) == fixture("icons/example.notes-1.0.0-icon.pbm"));

    // An icons.bin whose size is not the icons', or out of shape, is passed
    // over: the catalog stands, without it.
    std::string wrong = text;
    wrong.replace(wrong.find("\"size\":258"), 10, "\"size\":257");
    CHECK(store::parseCatalog(wrong, catalog, error));
    CHECK_EQ(catalog.apps.size(), size_t{2});
    CHECK_EQ(catalog.icons.size, uint32_t{0});
    wrong = text;
    size_t at = wrong.find("\"icons\":{");
    wrong.replace(wrong.find("\"sha256\":\"", at) + 10, 4, "zzzz");
    CHECK(store::parseCatalog(wrong, catalog, error));
    CHECK_EQ(catalog.apps.size(), size_t{2});
    CHECK_EQ(catalog.icons.size, uint32_t{0});
    // A catalog without it gives none.
    CHECK(store::parseCatalog(fixture("catalog.json"), catalog, error));
    CHECK_EQ(catalog.icons.size, uint32_t{0});
}

// tests/fixtures/store/categories: sdk/examples/counter (tools) and notes
// (work) with their store.json (serial 6000).
TEST(store_catalog_reads_the_category) {
    store::Catalog catalog;
    std::string error;
    const std::string text = fixture("categories/catalog.json");
    CHECK(store::verifySignature(text, fixture("categories/catalog.sig")));
    CHECK(store::parseCatalog(text, catalog, error));
    const store::Listing* counter = catalog.find("example.counter");
    const store::Listing* notes = catalog.find("example.notes");
    CHECK(counter != nullptr && notes != nullptr);
    if (counter == nullptr || notes == nullptr) return;
    CHECK_EQ(store::kCategories[static_cast<size_t>(counter->category)], std::string_view("tools"));
    CHECK_EQ(store::kCategories[static_cast<size_t>(notes->category)], std::string_view("work"));

    // One this firmware does not know, or not a string, is none: the app is still listed.
    for (const char* other : {"\"music\"", "7"}) {
        std::string changed = text;
        changed.replace(changed.find("\"tools\""), 7, other);
        CHECK(store::parseCatalog(changed, catalog, error));
        CHECK(catalog.find("example.counter") != nullptr && catalog.find("example.counter")->category == -1);
    }
    CHECK(store::parseCatalog(fixture("catalog.json"), catalog, error));
    CHECK_EQ(catalog.apps[0].category, -1);
}

// tests/fixtures/store/details: the same package published with the
// sdk/examples/counter/store.json beside it (serial 3000): a subtitle in the
// listing and details.json under its extras.
TEST(store_catalog_reads_the_subtitle_and_the_details_file) {
    store::Catalog catalog;
    std::string error;
    const std::string text = fixture("details/catalog.json");
    CHECK(store::verifySignature(text, fixture("details/catalog.sig")));
    CHECK(store::parseCatalog(text, catalog, error));
    const store::Listing* counter = catalog.find("example.counter");
    CHECK(counter != nullptr);
    if (counter == nullptr) return;
    CHECK_EQ(counter->subtitleZh, std::string("点一下加一"));
    CHECK_EQ(counter->subtitleEn, std::string("Tap to count"));
    const std::string details = fixture("files/example.counter-1.0.0-details.json");
    CHECK_EQ(counter->details.size, static_cast<uint32_t>(details.size()));
    CHECK_EQ(counter->bytes(), uint32_t{102 + 129 + 1990});  // the package alone

    // The catalog without either is the one before them: nothing to show.
    CHECK(store::parseCatalog(fixture("catalog.json"), catalog, error));
    CHECK(catalog.apps[0].subtitleEn.empty() && catalog.apps[0].subtitleZh.empty());
    CHECK_EQ(catalog.apps[0].details.size, uint32_t{0});
}

// What firmware from before subtitle and extras refuses (readListing in
// 110c465): a listing whose files are not exactly the three. What it passes
// over: any other key. The publisher keeps details.json out of files for this.
TEST(store_catalog_extras_stay_out_of_files_and_unknown_keys_pass) {
    store::Catalog catalog;
    std::string error;
    const std::string text = fixture("details/catalog.json");
    CHECK(text.find("\"files\":{\"manifest.json\"") != std::string::npos);
    size_t files = text.find("\"files\":");
    size_t extras = text.find("\"extras\":");
    CHECK(files != std::string::npos && extras > files);
    CHECK(text.substr(files, extras - files).find("details.json") == std::string::npos);

    // Keys this firmware does not know, in the listing and in extras.
    auto with = [&](const std::string& from, const std::string& to) {
        std::string changed = text;
        size_t at = changed.find(from);
        CHECK(at != std::string::npos);
        return changed.replace(at, from.size(), to);
    };
    CHECK(store::parseCatalog(with("\"extras\":{", "\"featured\":true,\"extras\":{\"shot-1.pbm\":{\"size\":15000,\"sha256\":\"00\"},"),
                              catalog, error));
    CHECK_EQ(catalog.apps[0].details.size, uint32_t{374});
}

TEST(store_catalog_refuses_a_bad_subtitle_or_details_file) {
    store::Catalog catalog;
    std::string error;
    const std::string text = fixture("details/catalog.json");
    auto with = [&](const std::string& from, const std::string& to) {
        std::string changed = text;
        size_t at = changed.find(from);
        CHECK(at != std::string::npos);
        return changed.replace(at, from.size(), to);
    };
    const std::string tooLong(store::kMaxSubtitleBytes + 1, 'x');
    const std::pair<std::string, std::string> bad[] = {
        {"\"en\":\"Tap to count\"", "\"en\":\"" + tooLong + "\""},
        {"\"en\":\"Tap to count\"", "\"en\":\"\""},
        {"\"subtitle\":{\"zh\":\"点一下加一\",\"en\":\"Tap to count\"}", "\"subtitle\":{\"zh\":\"点一下加一\"}"},
        {"\"subtitle\":{", "\"subtitle\":7,\"x\":{"},
        {"\"extras\":{\"details.json\"", "\"extras\":[],\"x\":{\"details.json\""},
        {"\"size\":374", "\"size\":0"},
        {"\"size\":374", "\"size\":" + std::to_string(store::kMaxDetailsBytes + 1)},
        {"ffa2453e481af58d03a7ded6486fc10d665191988782408b5cd35dc624bf5954", "ffa2"},
    };
    for (const auto& [from, to] : bad) {
        error.clear();
        CHECK(!store::parseCatalog(with(from, to), catalog, error));
        CHECK(!error.empty());
    }
    std::string ok = with("\"size\":374", "\"size\":" + std::to_string(store::kMaxDetailsBytes));
    CHECK(store::parseCatalog(ok, catalog, error));
}

TEST(store_details_are_parsed_by_language) {
    store::Details details;
    std::string error;
    CHECK(store::parseDetails(fixture("files/example.counter-1.0.0-details.json"), details, error));
    CHECK_EQ(details.whatsNew(true), std::string_view("第一个版本。"));
    CHECK_EQ(details.whatsNew(false), std::string_view("The first version."));
    CHECK(details.description(true).starts_with("最小的示例应用"));
    CHECK(details.description(false).starts_with("The smallest example app"));

    // Either part may be left out; zh falls back to en, as a name does.
    CHECK(store::parseDetails(R"({"description":{"en":"Only English"}})", details, error));
    CHECK_EQ(details.description(true), std::string_view("Only English"));
    CHECK(details.whatsNew(false).empty());
    CHECK(store::parseDetails("{}", details, error));
    CHECK(details.description(false).empty());

    // A move keeps the texts in their block.
    CHECK(store::parseDetails(R"({"whats_new":{"en":"New","zh":"新"}})", details, error));
    const char* block = details.whatsNew(true).data();
    store::Details moved = std::move(details);
    CHECK(moved.whatsNew(true).data() == block);
    CHECK_EQ(moved.whatsNew(true), std::string_view("新"));

    const std::string most(store::kMaxDescriptionBytes, 'x');
    CHECK(store::parseDetails(R"({"description":{"en":")" + most + "\"}}", details, error));
    const std::string bad[] = {
        "not json",
        "[]",
        R"({"description":"text"})",
        R"({"description":{"zh":"只有中文"}})",
        R"({"whats_new":{"en":""}})",
        R"({"description":{"en":")" + most + "x\"}}",
        R"({"whats_new":{"en":")" + std::string(store::kMaxWhatsNewBytes + 1, 'x') + "\"}}",
    };
    for (const std::string& text : bad) {
        error.clear();
        CHECK(!store::parseDetails(text, details, error));
        CHECK(!error.empty());
    }
}

// tests/fixtures/store/shots: the package published with the
// sdk/examples/counter/store.json that lists two screenshots (serial 4000).
// They are named in details.json alone: the catalog is as it was, so firmware
// from before them reads it, and passes over the key in details.json.
TEST(store_details_list_the_screenshots) {
    store::Catalog catalog;
    std::string error;
    const std::string text = fixture("shots/catalog.json");
    CHECK(store::verifySignature(text, fixture("shots/catalog.sig")));
    CHECK(store::parseCatalog(text, catalog, error));
    CHECK(text.find("shot") == std::string::npos);

    store::Details details;
    const std::string file = fixture("shots/example.counter-1.0.0-details.json");
    CHECK(store::parseDetails(file, details, error));
    CHECK(details.whatsNew(false) == "The first version.");
    CHECK_EQ(details.screenshotCount(), size_t{2});
    for (size_t i = 0; i < details.screenshotCount(); ++i) {
        const std::string shot = fixture("shots/example.counter-1.0.0-shot-" + std::to_string(i + 1) + ".pbm");
        core::Sha256 sha;
        sha.update(shot.data(), shot.size());
        CHECK_EQ(details.screenshot(i).size, static_cast<uint32_t>(shot.size()));
        CHECK(details.screenshot(i).sha256 == sha.finish());
        CHECK_EQ(core::pbmBits(shot, store::kScreenshotWidth, store::kScreenshotHeight).size(),
                 store::kScreenshotBitsBytes);
    }
    CHECK(store::parseDetails("{}", details, error));
    CHECK_EQ(details.screenshotCount(), size_t{0});

    const std::string ref = R"({"size":15011,"sha256":")" + std::string(64, 'a') + R"("})";
    const std::string most = "[" + ref + "," + ref + "," + ref + "]";
    CHECK(store::parseDetails(R"({"screenshots":)" + most + "}", details, error));
    CHECK_EQ(details.screenshotCount(), store::kMaxScreenshots);
    const std::string bad[] = {
        R"({"screenshots":)" + most.substr(0, most.size() - 1) + "," + ref + "]}",
        R"({"screenshots":)" + ref + "}",
        R"({"screenshots":[{"size":0,"sha256":")" + std::string(64, 'a') + R"("}]})",
        R"({"screenshots":[{"size":)" + std::to_string(store::kMaxScreenshotBytes + 1) + R"(,"sha256":")" +
            std::string(64, 'a') + R"("}]})",
        R"({"screenshots":[{"size":15011,"sha256":"ab"}]})",
    };
    for (const std::string& text : bad) {
        error.clear();
        CHECK(!store::parseDetails(text, details, error));
        CHECK(!error.empty());
    }
}

// --- The store: install, update, revoke, remove -----------------------------

namespace {

namespace stdfs = std::filesystem;

void run(uint32_t ms) {
    sys::runPending();
    while (ms > 0) {
        uint32_t step = std::max<uint32_t>(1, std::min(ms, sys::nextTimerDelayMs()));
        host::advance(step);
        ms -= step;
        sys::runPending();
    }
}

// A device online with an empty /data, and the release served from a fixture
// directory: tests/fixtures/store/<release>/ for catalog.json and catalog.sig
// ("" for the top one), and for the other files it has;
// tests/fixtures/store/files/ for the rest.
struct Device {
    std::string root;
    std::string release;
    std::map<std::string, std::string> replaced;  // asset name -> body served instead
    std::map<std::string, int> dropped;            // asset name -> connections that fail before it is served
    std::vector<std::string> requests;
    int changed = 0;

    Device() {
        std::string pattern = (stdfs::temp_directory_path() / "store-test-XXXXXX").string();
        root = mkdtemp(pattern.data());
        stdfs::create_directories(root + "/data");
        host::reset();
        host::setStorageRoot(root);
        host::setNetworks({{"Home", "", -55}});
        host::setHttpHandler([this](const hal::http::Request& request) { return serve(request); });
        svc::settings::begin();
        svc::network::begin();
        svc::network::join("Home", "");
        run(2000);
        store::onInstalledChanged([this] { ++changed; });
        store::prepare();
    }
    ~Device() {
        sys::setInstalledApps({});  // for the tests after this one
        std::error_code ec;
        stdfs::remove_all(root, ec);
    }

    hal::http::Response serve(const hal::http::Request& request) {
        hal::http::Response response;
        std::string prefix = store::kReleaseUrl;
        if (!request.url.starts_with(prefix)) return response;
        std::string name = request.url.substr(prefix.size());
        requests.push_back(name);
        if (int& drops = dropped[name]; drops > 0) {
            --drops;
            response.error = "offline";
            return response;
        }
        std::string body;
        if (auto it = replaced.find(name); it != replaced.end()) {
            body = it->second;
        } else {
            bool catalog = name.starts_with("catalog.");
            std::string here = __FILE__;
            std::string fixtures = here.substr(0, here.rfind('/')) + "/../fixtures/store/";
            std::string path = fixtures + (release.empty() ? "" : release + "/") + name;
            if (!catalog && (release.empty() || !stdfs::exists(path))) path = fixtures + "files/" + name;
            std::ifstream file(path, std::ios::binary);
            if (!file.good()) {
                response.status = 404;
                return response;
            }
            std::stringstream text;
            text << file.rdbuf();
            body = text.str();
        }
        response.status = 200;
        if (request.onData && !request.onData(reinterpret_cast<const uint8_t*>(body.data()), body.size())) {
            response.error = "cancelled";
        }
        return response;
    }

    bool exists(const std::string& virtualPath) const { return stdfs::exists(root + virtualPath); }
    void write(const std::string& virtualPath, const std::string& text) const {
        stdfs::create_directories(stdfs::path(root + virtualPath).parent_path());
        std::ofstream(root + virtualPath, std::ios::binary) << text;
    }
    std::string read(const std::string& virtualPath) const {
        std::ifstream file(root + virtualPath, std::ios::binary);
        std::stringstream text;
        text << file.rdbuf();
        return text.str();
    }

    store::Failure refresh() {
        CHECK(store::refresh());
        run(0);
        return store::snapshot().failure;
    }
    store::Failure install(const std::string& id) {
        CHECK(store::install(id));
        run(0);
        return store::snapshot().failure;
    }
    std::string installedDir(const std::string& id) const {
        for (const store::Installed& app : store::installed()) {
            if (app.id == id) return app.dir;
        }
        return "";
    }
};

}  // namespace

TEST(store_installs_updates_and_revokes_an_app) {
    Device device;
    CHECK(store::installed().empty());
    CHECK(device.install("example.counter") == store::Failure::NotListed);  // no catalog yet

    CHECK(device.refresh() == store::Failure::None);
    CHECK(store::snapshot().haveCatalog);
    CHECK(device.install("example.counter") == store::Failure::None);
    CHECK_EQ(device.installedDir("example.counter"), std::string("/data/apps/example.counter.1"));
    CHECK_EQ(device.read("/data/apps/example.counter.1/app.wasm").size(), size_t{1990});
    CHECK_EQ(device.changed, 1);
    CHECK_EQ(store::installed()[0].version, std::string("1.0.0"));

    // A reboot reads the same back.
    store::prepare();
    CHECK_EQ(device.installedDir("example.counter"), std::string("/data/apps/example.counter.1"));

    // An update goes into a new generation; the old one stays until the next sweep.
    device.release = "update";
    CHECK(device.refresh() == store::Failure::None);
    CHECK(device.install("example.counter") == store::Failure::None);
    CHECK_EQ(device.installedDir("example.counter"), std::string("/data/apps/example.counter.2"));
    CHECK_EQ(store::installed()[0].version, std::string("1.0.1"));
    CHECK(device.exists("/data/apps/example.counter.1"));
    CHECK(device.exists("/data/apps/example.counter.2"));
    CHECK_EQ(device.changed, 2);
    // Only a boot deletes it, before the app table is read: the operations
    // after an update may run before the table has moved off it.
    CHECK(device.install("example.counter") == store::Failure::None);
    CHECK(device.exists("/data/apps/example.counter.1"));
    CHECK(device.exists("/data/apps/example.counter.2"));
    store::prepare();
    CHECK(!device.exists("/data/apps/example.counter.2"));
    CHECK(!device.exists("/data/apps/example.counter.1"));
    CHECK(device.exists("/data/apps/example.counter.3/manifest.json"));

    // An older catalog is refused once a newer one was accepted, after a reboot too.
    device.release = "";
    CHECK(device.refresh() == store::Failure::OldCatalog);

    // A revoked version is uninstalled.
    device.release = "revoke";
    CHECK(device.refresh() == store::Failure::None);
    CHECK(store::installed().empty());
    CHECK_EQ(device.changed, 4);
    store::prepare();
    CHECK(!device.exists("/data/apps/example.counter.3"));
    device.release = "update";
    CHECK(device.refresh() == store::Failure::OldCatalog);
}

TEST(store_refuses_what_is_not_signed_or_not_as_listed) {
    Device device;
    device.replaced["catalog.sig"] = fixture("catalog.stranger.sig");
    CHECK(device.refresh() == store::Failure::BadSignature);
    CHECK(!store::snapshot().haveCatalog);
    device.replaced.clear();
    CHECK(device.refresh() == store::Failure::None);

    // One byte of the module changed: nothing is written, nothing installed.
    std::string here = __FILE__;
    std::ifstream file(here.substr(0, here.rfind('/')) + "/../fixtures/store/files/example.counter-1.0.0-app.wasm",
                       std::ios::binary);
    std::stringstream text;
    text << file.rdbuf();
    std::string changed = text.str();
    changed[100] ^= 1;
    device.replaced["example.counter-1.0.0-app.wasm"] = changed;
    CHECK(device.install("example.counter") == store::Failure::Corrupt);
    CHECK(store::installed().empty());
    CHECK(!device.exists("/data/apps/example.counter.1"));
    CHECK_EQ(device.changed, 0);

    // A longer file is cut off at its listed size and not asked for again.
    device.replaced["example.counter-1.0.0-app.wasm"] = text.str() + std::string(100000, 'x');
    device.requests.clear();
    CHECK(device.install("example.counter") == store::Failure::Corrupt);
    CHECK_EQ(std::count(device.requests.begin(), device.requests.end(), "example.counter-1.0.0-app.wasm"), 1);
    CHECK(store::installed().empty());

    device.replaced.clear();
    CHECK(device.install("example.counter") == store::Failure::None);
}

TEST(store_index_survives_a_write_cut_short) {
    Device device;
    CHECK(device.refresh() == store::Failure::None);  // serial 1000: the first index write
    CHECK(device.install("example.counter") == store::Failure::None);
    // Two writes so far, one in each file; the newer names the app.
    std::string a = device.read("/data/store-a"), b = device.read("/data/store-b");
    CHECK(!a.empty() && !b.empty());
    const char* newer = b.find("example.counter") != std::string::npos ? "/data/store-b" : "/data/store-a";

    // Power lost while writing the newer one: the older counts, and the
    // generation only the newer named is deleted.
    std::string text = device.read(newer);
    device.write(newer, text.substr(0, text.size() / 2));
    store::prepare();
    CHECK(store::installed().empty());
    CHECK(!device.exists("/data/apps/example.counter.1"));

    // A directory a download cut short left is deleted; a developer's own stays.
    device.write("/data/apps/example.counter.7/app.wasm", "partial");
    device.write("/data/apps/example.dev/manifest.json", "{}");
    store::prepare();
    CHECK(!device.exists("/data/apps/example.counter.7"));
    CHECK(device.exists("/data/apps/example.dev/manifest.json"));

    // Both files unreadable: the apps stay on disk, not shown.
    CHECK(device.install("example.counter") == store::Failure::NotListed);  // the reboot dropped the catalog
    CHECK(device.refresh() == store::Failure::None);
    CHECK(device.install("example.counter") == store::Failure::None);
    std::string dir = device.installedDir("example.counter");
    device.write("/data/store-a", "x");
    device.write("/data/store-b", "x");
    store::prepare();
    CHECK(store::installed().empty());
    CHECK(device.exists(dir + "/app.wasm"));
    // Nothing is written then: not a new index without the app, nor an older
    // catalog's serial; a boot that reads the files again finds all as it was.
    CHECK(device.refresh() == store::Failure::Storage);
    CHECK(!store::snapshot().haveCatalog);
    CHECK_EQ(device.read("/data/store-a"), std::string("x"));
    CHECK_EQ(device.read("/data/store-b"), std::string("x"));
    store::prepare();
    CHECK(device.exists(dir + "/app.wasm"));
}

// The first index write of all was cut short: nothing was installed yet, and the store starts over.
TEST(store_first_index_write_cut_short) {
    Device device;
    device.write("/data/store-a", "{\"seq\":1,");
    store::prepare();
    CHECK(device.refresh() == store::Failure::None);
    CHECK(device.install("example.counter") == store::Failure::None);
    store::prepare();
    CHECK_EQ(store::installed().size(), size_t{1});
}

// The catalog is fetched again when it is hours old, and daily once there is a reason to.
TEST(store_catalog_is_refreshed_with_age) {
    Device device;
    run(49 * 3'600'000);
    CHECK(device.requests.empty());  // never opened, nothing installed
    CHECK(store::refreshIfOld());
    run(0);
    CHECK(!store::refreshIfOld());
    run(store::kShownForMs);
    CHECK(store::refreshIfOld());
    run(0);
    CHECK(device.install("example.counter") == store::Failure::None);
    device.requests.clear();
    run(49 * 3'600'000);
    CHECK_EQ(std::count(device.requests.begin(), device.requests.end(), "catalog.json"), 2);
}

TEST(store_remove_deletes_the_app_and_its_data) {
    Device device;
    CHECK(device.refresh() == store::Failure::None);
    CHECK(device.install("example.counter") == store::Failure::None);
    device.write("/data/appdata/example.counter/a", "saved");
    store::Failure told = store::Failure::Cancelled;
    CHECK(store::remove("example.counter", [&](store::Failure failure) { told = failure; }));
    run(0);
    CHECK(store::snapshot().failure == store::Failure::None);
    CHECK(told == store::Failure::None);
    CHECK(store::installed().empty());
    CHECK(!device.exists("/data/appdata/example.counter"));
    CHECK_EQ(device.changed, 2);
    store::prepare();
    CHECK(!device.exists("/data/apps/example.counter.1"));
}

// Power can go between the two steps: what is left must be an app to remove again, not data
// the user cannot reach.
TEST(store_remove_deletes_the_data_before_the_index_forgets_the_app) {
    Device device;
    CHECK(device.refresh() == store::Failure::None);
    CHECK(device.install("example.counter") == store::Failure::None);
    device.write("/data/appdata/example.counter/save-a", "saved");
    // The index cannot be written: where the power would go.
    for (const char* file : {"/data/store-a", "/data/store-b"}) {
        stdfs::remove(device.root + file);
        stdfs::create_directories(device.root + file + "/x");
    }
    store::Failure told = store::Failure::None;
    CHECK(store::remove("example.counter", [&](store::Failure failure) { told = failure; }));
    run(0);
    CHECK(store::snapshot().failure == store::Failure::Storage);
    CHECK(told == store::Failure::Storage);
    CHECK_EQ(store::installed().size(), size_t{1});
    CHECK(!device.exists("/data/appdata/example.counter"));
}

TEST(store_deletes_the_data_of_an_app_it_withdrew) {
    Device device;
    CHECK(device.refresh() == store::Failure::None);
    CHECK(device.install("example.counter") == store::Failure::None);
    device.write("/data/appdata/example.counter/save-a", "saved");
    device.write("/data/appdata/owner.dev/save-a", "saved");
    device.write("/data/apps/owner.dev/manifest.json", "{}");
    device.write("/data/appdata/owner.gone/save-a", "saved");
    device.release = "update";  // listed, and installed or not, its data stays
    CHECK(device.refresh() == store::Failure::None);
    CHECK(device.exists("/data/appdata/example.counter/save-a"));
    CHECK(!device.exists("/data/appdata/owner.gone"));
    CHECK(device.install("example.counter") == store::Failure::None);  // the version revoked next
    device.release = "revoke";  // and lists no other version of it
    CHECK(device.refresh() == store::Failure::None);
    CHECK(store::installed().empty());
    CHECK(!device.exists("/data/appdata/example.counter"));
    CHECK(device.exists("/data/appdata/owner.dev/save-a"));  // a developer's copy keeps its data
}

TEST(store_runs_one_operation_at_a_time) {
    Device device;
    host::holdWorkers(true);
    CHECK(store::refresh());
    CHECK(store::snapshot().phase == store::Phase::Checking);
    CHECK(!store::refresh());
    CHECK(!store::install("example.counter"));
    CHECK_EQ(host::heldWorkers(), size_t{1});
    host::runHeldWorker();
    host::holdWorkers(false);
    CHECK(store::snapshot().phase == store::Phase::Idle);
    CHECK(store::snapshot().haveCatalog);
    CHECK(store::install("example.counter"));
}

TEST(store_apps_are_in_the_app_table_before_a_developers_copy) {
    Device device;
    // A developer's copy of the same id, named apart.
    device.write("/data/apps/example.counter/manifest.json",
                 R"({"id": "example.counter", "version": "0.0.1", "api": 1, "name": {"en": "Dev Counter"}})");
    std::string here = __FILE__;
    std::ifstream icon(here.substr(0, here.rfind('/')) + "/../fixtures/store/files/example.counter-1.0.0-icon.pbm",
                       std::ios::binary);
    std::stringstream bits;
    bits << icon.rdbuf();
    device.write("/data/apps/example.counter/icon.pbm", bits.str());
    CHECK(wasm::installApps());
    const sys::AppInfo* app = sys::findApp("example.counter");
    CHECK(app != nullptr && std::string(app->nameEn) == "Dev Counter");

    // Installing rescans: the store's generation takes its place.
    CHECK(device.refresh() == store::Failure::None);
    CHECK(device.install("example.counter") == store::Failure::None);
    run(0);
    app = sys::findApp("example.counter");
    CHECK(app != nullptr && std::string(app->nameEn) == "Counter");

    // Removed from the store, the developer's copy is back.
    CHECK(store::remove("example.counter"));
    run(0);
    app = sys::findApp("example.counter");
    CHECK(app != nullptr && std::string(app->nameEn) == "Dev Counter");

    // A generation directory must hold its own id.
    wasm::Package package;
    std::string error;
    device.write("/data/apps/example.other.3/manifest.json", device.read("/data/apps/example.counter/manifest.json"));
    device.write("/data/apps/example.other.3/icon.pbm", bits.str());
    CHECK(!wasm::readPackage("/data/apps/example.other.3", package, error));
    CHECK(wasm::readPackage("/data/apps/example.counter", package, error));
}

TEST(store_downloads_ride_out_a_network_that_comes_back) {
    Device device;
    // Ten failed connections take 1+2+4+8+15*6 s of pauses, under the 180 s
    // allowed without a new byte.
    device.dropped["catalog.json"] = 10;
    CHECK(device.refresh() == store::Failure::None);
    device.dropped["example.counter-1.0.0-app.wasm"] = 3;
    CHECK(device.install("example.counter") == store::Failure::None);

    // Gone for good: it gives up, and nothing is installed.
    CHECK(store::remove("example.counter"));
    run(0);
    device.dropped["example.counter-1.0.0-icon.pbm"] = 1000;
    uint32_t before = hal::millis();
    CHECK(device.install("example.counter") == store::Failure::Network);
    CHECK(hal::millis() - before >= 180'000);
    CHECK(hal::millis() - before < 200'000);
    CHECK(store::installed().empty());

    // Not there (404): no retries.
    device.dropped.clear();
    device.requests.clear();
    device.release = "missing";
    CHECK(device.refresh() == store::Failure::Network);
    CHECK_EQ(device.requests.size(), size_t{1});
}

TEST(store_operations_can_be_cancelled) {
    Device device;
    CHECK(device.refresh() == store::Failure::None);
    host::holdWorkers(true);
    CHECK(store::install("example.counter"));
    store::cancel();
    host::runHeldWorker();
    host::holdWorkers(false);
    run(0);
    CHECK(store::snapshot().failure == store::Failure::Cancelled);
    CHECK(store::installed().empty());
    CHECK_EQ(device.changed, 0);
    // The next one starts afresh.
    CHECK(device.install("example.counter") == store::Failure::None);
    // Removing what the store did not install says so.
    CHECK(store::remove("example.other"));
    run(0);
    CHECK(store::snapshot().failure == store::Failure::NotListed);
}

// An app's details come from the file the catalog lists for it, checked
// against its SHA-256, and are never asked for when it lists none.
TEST(store_fetches_details_as_the_catalog_lists_them) {
    Device device;
    device.release = "details";
    CHECK(device.refresh() == store::Failure::None);
    const store::Snapshot s = store::snapshot();
    const store::Listing* counter = s.catalog.find("example.counter");
    CHECK(counter != nullptr);
    if (counter == nullptr) return;
    std::shared_ptr<const store::Details> got;
    int calls = 0;
    auto fetch = [&](const store::Listing& listing) {
        store::fetchDetails(listing, [&](std::shared_ptr<const store::Details> details) {
            ++calls;
            got = std::move(details);
        });
        run(0);
    };
    fetch(*counter);
    CHECK_EQ(calls, 1);
    CHECK(got != nullptr && got->whatsNew(false) == "The first version.");

    device.replaced["example.counter-1.0.0-details.json"] = std::string(counter->details.size, ' ');
    fetch(*counter);
    CHECK_EQ(calls, 2);
    CHECK(got == nullptr);  // the right size, not the catalog's bytes

    store::Listing without = *counter;
    without.details = {};
    size_t before = device.requests.size();
    fetch(without);
    CHECK_EQ(calls, 3);
    CHECK(got == nullptr);
    CHECK_EQ(device.requests.size(), before);
}

// A screenshot comes from shot-<n>.pbm as details.json lists it, checked
// against its SHA-256; its pixel rows are read in the file's own block.
TEST(store_fetches_screenshots_as_the_details_list_them) {
    Device device;
    device.release = "shots";
    CHECK(device.refresh() == store::Failure::None);
    const store::Snapshot s = store::snapshot();
    const store::Listing* counter = s.catalog.find("example.counter");
    CHECK(counter != nullptr);
    if (counter == nullptr) return;
    store::Details details;
    std::string error;
    CHECK(store::parseDetails(fixture("shots/example.counter-1.0.0-details.json"), details, error));
    std::shared_ptr<const store::Screenshot> got;
    auto fetch = [&](size_t index, const store::FileRef& file) {
        got.reset();
        store::fetchScreenshot(*counter, index, file, [&](std::shared_ptr<const store::Screenshot> shot) {
            got = std::move(shot);
        });
        run(0);
    };
    fetch(1, details.screenshot(1));
    CHECK(device.requests.back() == "example.counter-1.0.0-shot-2.pbm");
    CHECK(got != nullptr);
    if (got == nullptr) return;
    CHECK_EQ(got->file, fixture("shots/example.counter-1.0.0-shot-2.pbm"));
    CHECK_EQ(got->bits, got->file.size() - store::kScreenshotBitsBytes);

    // The second's bytes for the first: the size matches, the SHA-256 does not.
    fetch(0, details.screenshot(1));
    CHECK(got == nullptr);
    // Checked, but not a screenshot: an icon's PBM.
    const std::string icon = fixture("files/example.counter-1.0.0-icon.pbm");
    device.replaced["example.counter-1.0.0-shot-1.pbm"] = icon;
    store::FileRef file{.size = static_cast<uint32_t>(icon.size())};
    core::Sha256 sha;
    sha.update(icon.data(), icon.size());
    file.sha256 = sha.finish();
    fetch(0, file);
    CHECK(got == nullptr);
}
