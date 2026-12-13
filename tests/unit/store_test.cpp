#include <fstream>
#include <sstream>
#include <string>

#include "core/json.h"
#include "svc/store_catalog.h"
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
        {"\"size\":1990", "\"size\":65537"},  // app.wasm over core::kMaxAppModuleBytes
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
}
