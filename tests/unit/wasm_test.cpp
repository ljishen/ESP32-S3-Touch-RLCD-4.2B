// The WebAssembly host (main/wasm) against the example app in sdk/examples and
// the modules in tests/fixtures/wasm, which tools/build_wasm.sh builds.
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

#include "core/app_manifest.h"
#include "core/l10n.h"
#include "platform/host/host.h"
#include "test.h"
#include "wasm/package.h"
#include "wasm/runtime.h"
#include "wasm/screen.h"
#include "sys/app.h"
#include "sys/runtime.h"
#include "ui/controls/list_screen.h"
#include "wasm_export.h"

namespace stdfs = std::filesystem;

namespace {

std::string fixture(const std::string& name) {
    const std::string here = __FILE__;
    return here.substr(0, here.rfind('/')) + "/../fixtures/wasm/" + name;
}

const std::string kCounter = [] {
    const std::string here = __FILE__;
    return here.substr(0, here.rfind('/')) + "/../../sdk/examples/counter";
}();

std::vector<uint8_t> bytes(const std::string& name) {
    std::ifstream file(name == "counter" ? kCounter + "/app.wasm" : fixture(name), std::ios::binary);
    return {std::istreambuf_iterator<char>(file), {}};
}

std::unique_ptr<wasm::App> load(const std::string& name, std::string& error) {
    return wasm::App::load(bytes(name), error);
}

// Why `name` stops when asked for screen 0, or "" if it does not.
std::string buildError(const std::string& name) {
    std::string error;
    auto app = load(name, error);
    CHECK(app != nullptr);
    if (app == nullptr) return error;
    wasm::Page page;
    CHECK(!app->build(0, page));
    CHECK(app->stopped());
    CHECK(page.sections.empty());
    return app->error();
}

void uleb(std::vector<uint8_t>& out, uint32_t n) {
    do {
        uint8_t byte = n & 0x7F;
        n >>= 7;
        out.push_back(byte | (n != 0 ? 0x80 : 0));
    } while (n != 0);
}

void section(std::vector<uint8_t>& out, uint8_t id, const std::vector<uint8_t>& body) {
    out.push_back(id);
    uleb(out, static_cast<uint32_t>(body.size()));
    out.insert(out.end(), body.begin(), body.end());
}

void name(std::vector<uint8_t>& out, const std::string& text) {
    uleb(out, static_cast<uint32_t>(text.size()));
    out.insert(out.end(), text.begin(), text.end());
}

// A module whose rlcd_build and rlcd_event do nothing, with a memory of `pages`
// pages holding `dataBytes` bytes of data, and the extras that must be refused.
struct Shape {
    uint32_t pages = 1;
    size_t dataBytes = 0;
    int functions = 0;                // extra functions of ordinary code
    int loadsPerFunction = 0;         // each a load and a store at address 0
    bool start = false;               // function 2, () -> (), as the start function
    bool postInstantiate = false;     // function 2 exported as __post_instantiate
    bool ctors = false;               // function 2 exported as __wasm_call_ctors
};
std::vector<uint8_t> module(const Shape& shape) {
    std::vector<uint8_t> m = {0x00, 'a', 's', 'm', 1, 0, 0, 0};
    section(m, 1, {3, 0x60, 1, 0x7F, 0, 0x60, 3, 0x7F, 0x7F, 0x7F, 0, 0x60, 0, 0});
    std::vector<uint8_t> functions;
    uleb(functions, static_cast<uint32_t>(3 + shape.functions));
    functions.insert(functions.end(), {0, 1, 2});
    functions.insert(functions.end(), static_cast<size_t>(shape.functions), 2);
    section(m, 3, functions);
    std::vector<uint8_t> memory = {1, 0};
    uleb(memory, shape.pages);
    section(m, 5, memory);
    std::vector<uint8_t> exports = {static_cast<uint8_t>(shape.postInstantiate || shape.ctors ? 3 : 2)};
    name(exports, "rlcd_build");
    exports.insert(exports.end(), {0, 0});
    name(exports, "rlcd_event");
    exports.insert(exports.end(), {0, 1});
    if (shape.postInstantiate || shape.ctors) {
        name(exports, shape.ctors ? "__wasm_call_ctors" : "__post_instantiate");
        exports.insert(exports.end(), {0, 2});
    }
    section(m, 7, exports);
    if (shape.start) section(m, 8, {2});
    std::vector<uint8_t> code;
    uleb(code, static_cast<uint32_t>(3 + shape.functions));
    code.insert(code.end(), {2, 0, 0x0B, 2, 0, 0x0B, 2, 0, 0x0B});
    std::vector<uint8_t> body = {0};  // no locals
    for (int i = 0; i < shape.loadsPerFunction; ++i) {
        // i32.const 0, i32.const 0, i32.load, i32.store
        body.insert(body.end(), {0x41, 0, 0x41, 0, 0x28, 2, 0, 0x36, 2, 0});
    }
    body.push_back(0x0B);
    for (int i = 0; i < shape.functions; ++i) {
        uleb(code, static_cast<uint32_t>(body.size()));
        code.insert(code.end(), body.begin(), body.end());
    }
    section(m, 10, code);
    if (shape.dataBytes > 0) {
        std::vector<uint8_t> data = {1, 0, 0x41, 0, 0x0B};
        uleb(data, static_cast<uint32_t>(shape.dataBytes));
        data.resize(data.size() + shape.dataBytes, 0x5A);
        section(m, 11, data);
    }
    return m;
}

const wasm::RowSpec& rowAt(const wasm::Page& page, size_t section, size_t row) {
    return page.sections.at(section).rows.at(row);
}

// /data in a temp directory, removed when the test ends.
struct Storage {
    std::string root;
    Storage() {
        std::string pattern = (stdfs::temp_directory_path() / "wasm-test-XXXXXX").string();
        root = mkdtemp(pattern.data());
        stdfs::create_directories(root + "/data/apps");
        host::reset();
        host::setStorageRoot(root);
    }
    ~Storage() {
        std::error_code ec;
        stdfs::remove_all(root, ec);
    }
    // Copies the counter package as /data/apps/<as>.
    std::string install(const std::string& as) const {
        stdfs::copy(kCounter, root + "/data/apps/" + as, stdfs::copy_options::recursive);
        return root + "/data/apps/" + as;
    }
};

}  // namespace

TEST(wasm_counter_describes_its_screens) {
    core::setLanguage(core::Language::Chinese);
    std::string error;
    auto app = load("counter", error);
    CHECK_EQ(error, std::string());
    CHECK(app != nullptr);
    if (app == nullptr) return;

    wasm::Page page;
    CHECK(app->build(0, page));
    CHECK_EQ(app->error(), std::string());
    if (app->stopped()) return;
    CHECK_EQ(page.title, std::string("计数器"));
    CHECK_EQ(page.sections.size(), size_t{2});
    CHECK_EQ(rowAt(page, 0, 0).title, std::string("计数"));
    CHECK_EQ(rowAt(page, 0, 0).value, std::string("0"));
    CHECK_EQ(rowAt(page, 0, 0).id, 0);
    CHECK_EQ(rowAt(page, 0, 1).id, 2);
    CHECK_EQ(page.sections[1].header, std::string("设置"));
    CHECK(rowAt(page, 1, 0).accessory == wasm::Accessory::SwitchOff);
    CHECK(rowAt(page, 1, 1).accessory == wasm::Accessory::Chevron);
    CHECK(app->takeRequests().empty());

    // Add twelve times: the count needs two digits.
    for (int i = 0; i < 12; ++i) {
        CHECK(app->event(0, 2, 0));
        auto requests = app->takeRequests();
        CHECK_EQ(requests.size(), size_t{1});
        CHECK(requests.size() == 1 && requests[0].kind == wasm::Request::Kind::Reload);
    }
    CHECK(app->build(0, page));
    CHECK_EQ(rowAt(page, 0, 0).value, std::string("12"));

    // Double, then Add counts two.
    CHECK(app->event(0, 5, 1));
    app->takeRequests();
    CHECK(app->event(0, 2, 0));
    app->takeRequests();
    CHECK(app->build(0, page));
    CHECK_EQ(rowAt(page, 0, 0).value, std::string("14"));
    CHECK(rowAt(page, 1, 0).accessory == wasm::Accessory::SwitchOn);

    // Details pushes screen 1; Back pops it.
    CHECK(app->event(0, 4, 0));
    auto requests = app->takeRequests();
    CHECK(requests.size() == 1 && requests[0].kind == wasm::Request::Kind::Push && requests[0].screen == 1);
    CHECK(app->build(1, page));
    CHECK_EQ(page.title, std::string("详情"));
    CHECK_EQ(rowAt(page, 0, 0).value, std::string("14"));
    CHECK(app->event(1, 6, 0));
    requests = app->takeRequests();
    CHECK(requests.size() == 1 && requests[0].kind == wasm::Request::Kind::Pop);

    // Reset.
    CHECK(app->event(0, 3, 0));
    app->takeRequests();
    CHECK(app->build(0, page));
    CHECK_EQ(rowAt(page, 0, 0).value, std::string("0"));
    CHECK(!app->stopped());
}

TEST(wasm_counter_follows_the_language) {
    core::setLanguage(core::Language::English);
    std::string error;
    auto app = load("counter", error);
    CHECK(app != nullptr);
    wasm::Page page;
    CHECK(app != nullptr && app->build(0, page));
    CHECK_EQ(page.title, std::string("Counter"));
    CHECK_EQ(page.sections.at(1).footer, std::string("Add counts two when on."));
    core::setLanguage(core::Language::Chinese);
}

TEST(wasm_app_that_breaks_a_rule_stops) {
    CHECK_EQ(buildError("loop.wasm"), std::string("instruction limit exceeded"));
    // A call into the system counts as one instruction: a loop of them stops too.
    CHECK_EQ(buildError("import_loop.wasm"), std::string("instruction limit exceeded"));
    CHECK_EQ(buildError("outside.wasm"), std::string("out of bounds memory access"));
    CHECK_EQ(buildError("long_text.wasm"), std::string("text longer than 256 bytes"));
    CHECK_EQ(buildError("many_rows.wasm"), std::string("more than 64 rows"));
    CHECK_EQ(buildError("nav_in_build.wasm"), std::string("navigation inside rlcd_build"));

    std::string error;
    auto app = load("row_in_event.wasm", error);
    CHECK(app != nullptr);
    if (app == nullptr) return;
    wasm::Page page;
    CHECK(app->build(0, page));
    CHECK_EQ(page.title, std::string("ok"));
    CHECK(!app->event(0, 1, 0));
    CHECK_EQ(app->error(), std::string("screen content outside rlcd_build"));
    // Stopped for good.
    CHECK(!app->build(0, page));
    CHECK(!app->event(0, 1, 0));
}

TEST(wasm_stopped_app_frees_its_memory) {
    // Loading and stopping many apps must not use up the runtime's pool.
    for (int i = 0; i < 200; ++i) {
        CHECK_EQ(buildError("loop.wasm"), std::string("instruction limit exceeded"));
    }
    std::string error;
    CHECK(load("counter", error) != nullptr);
}

TEST(wasm_app_compiles_then_instantiates) {
    // The shell compiles on hal::compute's task and instantiates on the UI thread.
    std::string error;
    auto app = wasm::App::compile(bytes("counter"), error);
    CHECK(app != nullptr);
    if (app == nullptr) return;
    CHECK(app->instantiate(error));
    CHECK_EQ(error, std::string());
    wasm::Page page;
    CHECK(app->build(0, page));
    CHECK(!page.sections.empty());
}

TEST(wasm_module_that_does_not_fit_is_refused) {
    std::string error;
    CHECK(load("no_event.wasm", error) == nullptr);
    CHECK_EQ(error, std::string("missing rlcd_build(i32) or rlcd_event(i32, i32, i32)"));
    CHECK(load("unknown_import.wasm", error) == nullptr);
    CHECK_EQ(error, std::string("unknown import rlcd_ui_v1.draw_pixels"));
    CHECK(wasm::App::load({}, error) == nullptr);
    CHECK(wasm::App::load(std::vector<uint8_t>(wasm::kMaxModuleBytes + 1), error) == nullptr);
    CHECK(wasm::App::load({0, 'a', 's', 'm', 1, 0, 0, 0, 0xFF}, error) == nullptr);
    CHECK(!error.empty());
}

TEST(wasm_module_that_would_run_unbudgeted_or_map_too_much_is_refused) {
    std::string error;
    CHECK(wasm::App::load(module({}), error) != nullptr);
    CHECK(wasm::App::load(module({.start = true}), error) == nullptr);
    CHECK_EQ(error, std::string("module has a start function"));
    CHECK(wasm::App::load(module({.postInstantiate = true}), error) == nullptr);
    CHECK_EQ(error, std::string("module exports __post_instantiate"));
    CHECK(wasm::App::load(module({.ctors = true}), error) == nullptr);
    CHECK_EQ(error, std::string("module exports __wasm_call_ctors"));
    CHECK(wasm::App::load(module({.pages = wasm::kMaxMemoryPages}), error) != nullptr);
    CHECK(wasm::App::load(module({.pages = wasm::kMaxMemoryPages + 1}), error) == nullptr);
    CHECK_EQ(error, "memory larger than " + std::to_string(wasm::kMaxMemoryPages) + " pages");
    CHECK(wasm::App::load(module({.pages = 4096}), error) == nullptr);
}

TEST(wasm_two_largest_apps_fit_at_once) {
    // Opening another app launches it before the old launch is gone.
    // Code, not data, is what the loader keeps in the pool: a module of
    // kMaxModuleBytes as a few long functions, and as many short ones.
    for (Shape largest : {Shape{.functions = 250, .loadsPerFunction = 25}, Shape{.functions = 1450, .loadsPerFunction = 4}}) {
        size_t size = module(largest).size();
        CHECK(size <= wasm::kMaxModuleBytes && size > wasm::kMaxModuleBytes * 9 / 10);
        std::string error;
        // The runtime starts with the first load; before that there is no pool to read.
        CHECK(wasm::App::load(module({}), error) != nullptr);
        mem_alloc_info_t before{}, after{};
        CHECK(wasm_runtime_get_mem_alloc_info(&before));
        auto first = wasm::App::load(module(largest), error);
        CHECK_EQ(error, std::string());
        wasm_runtime_get_mem_alloc_info(&after);
        // The test means something only if one copy takes a good part of the pool.
        CHECK(before.total_free_size - after.total_free_size > before.total_size / 5);
        auto second = wasm::App::load(module(largest), error);
        CHECK_EQ(error, std::string());
        CHECK(first != nullptr && second != nullptr);
        wasm::Page page;
        CHECK(second != nullptr && second->build(0, page));
    }
}

TEST(wasm_compiler_calls_link_against_the_sdk) {
    std::string error;
    auto app = load("compiler_calls.wasm", error);
    CHECK_EQ(error, std::string());
    if (app == nullptr) return;
    wasm::Page page;
    CHECK(app->event(3, 1, 0) && app->event(3, 2, 0) && app->build(3, page));
    CHECK_EQ(page.title, std::string("1"));
}

TEST(wasm_loading_row_waits_for_a_slow_compile) {
    core::setLanguage(core::Language::Chinese);
    Storage storage;
    storage.install("example.counter");
    wasm::Package package;
    std::string error;
    CHECK(wasm::readPackage("/data/apps/example.counter", package, error));
    auto titles = [](ui::Screen& screen) {
        ui::ListView& list = screen.listScreen()->list();
        std::string text;
        for (size_t i = 0; i < list.rowCount(); ++i) text += list.row(i).title + "|";
        return text;
    };
    host::holdWorkers(true);  // the compile waits, as behind a busy compute task
    auto root = wasm::makeRoot(std::make_shared<const wasm::Package>(package));
    root->frame = {0, 0, 400, 300};
    for (int i = 0; i < 3; ++i) root->layoutIfNeeded();  // a list arranges rows once it has a width
    CHECK_EQ(titles(*root), std::string());  // a quick load would show no "Loading…"
    host::advance(250);
    sys::runPending();
    CHECK_EQ(titles(*root), std::string());
    host::advance(100);
    sys::runPending();
    CHECK_EQ(titles(*root), std::string("正在载入…|"));
    CHECK_EQ(host::heldWorkers(), size_t{1});
    host::runHeldWorker();
    sys::runPending();
    CHECK_EQ(titles(*root).rfind("计数|", 0), size_t{0});
    host::holdWorkers(false);
}

TEST(wasm_package_is_read_and_checked) {
    Storage storage;
    std::string dir = storage.install("example.counter");
    wasm::Package package;
    std::string error;
    CHECK(wasm::readPackage("/data/apps/example.counter", package, error));
    CHECK_EQ(error, std::string());
    CHECK_EQ(package.id, std::string("example.counter"));
    CHECK_EQ(package.nameZh, std::string("计数器"));
    CHECK_EQ(package.nameEn, std::string("Counter"));
    CHECK_EQ(package.version, std::string("1.0.0"));
    CHECK_EQ(package.glyph.width, 30);
    CHECK_EQ(package.glyphBits.size(), size_t{4 * 30});
    // The centre of the plus is ink; the corner is paper.
    CHECK(package.glyphBits[15 * 4 + 1] != 0);
    CHECK_EQ(package.glyphBits[0], 0);

    // The directory must carry the id.
    storage.install("example.other");
    CHECK(!wasm::readPackage("/data/apps/example.other", package, error));
    CHECK(!error.empty());
    // An installed id has a dot, so it never takes a built-in app's.
    std::string plain = storage.install("counter");
    std::ofstream(plain + "/manifest.json")
        << "{\"id\": \"counter\", \"version\": \"1.0.0\", \"api\": 1, \"name\": {\"zh\": \"a\", \"en\": \"a\"}}";
    CHECK(!wasm::readPackage("/data/apps/counter", package, error));
    CHECK(error.rfind("id must be", 0) == 0);

    // The manifest's fields, one broken at a time.
    auto manifest = [&](const std::string& fields) {
        std::ofstream(dir + "/manifest.json")
            << "{\"id\": \"example.counter\", \"name\": {\"zh\": \"a\", \"en\": \"a\"}, " << fields << "}";
        return wasm::readPackage("/data/apps/example.counter", package, error);
    };
    CHECK(manifest("\"version\": \"2.10.0\", \"api\": 1"));
    CHECK_EQ(package.version, std::string("2.10.0"));
    CHECK(manifest("\"version\": \"1.0.0\", \"api\": 1, \"permissions\": []"));
    // api is the lowest level the app needs: one this host does not reach is refused.
    CHECK(!manifest("\"version\": \"1.0.0\", \"api\": 3"));
    CHECK_EQ(error, "manifest api must be 1 to " + std::to_string(wasm::kApiLevel));
    // Routes (level 2): names to the screens the assistant can open.
    CHECK(manifest("\"version\": \"1.0.0\", \"api\": 2, \"routes\": {\"history\": 3, \"new_item\": 1}"));
    CHECK(package.routes == core::AppRoutes({{"history", 3}, {"new_item", 1}}));
    CHECK(manifest("\"version\": \"1.0.0\", \"api\": 2"));
    CHECK(package.routes.empty());
    CHECK(!manifest("\"version\": \"1.0.0\", \"api\": 1, \"routes\": {\"history\": 3}"));  // needs level 2
    for (const char* routes : {"[]", "{\"History\": 3}", "{\"a-b\": 3}", "{\"\": 3}", "{\"history\": 0}",
                               "{\"history\": 1.5}", "{\"history\": \"3\"}",
                               "{\"a\": 1, \"b\": 1, \"c\": 1, \"d\": 1, \"e\": 1, \"f\": 1, \"g\": 1, \"h\": 1, \"i\": 1}",
                               "{\"abcdefghijklmnopqrstuvwxy\": 1}"}) {
        CHECK(!manifest(std::string("\"version\": \"1.0.0\", \"api\": 2, \"routes\": ") + routes));
    }
    CHECK(!manifest("\"version\": \"1.0.0\", \"api\": 0"));
    CHECK(!manifest("\"version\": \"1.0.0\""));
    CHECK(manifest("\"version\": \"0.999999999.10\", \"api\": 1"));
    for (const char* version : {"", "1.0", "1.0.0.0", "1..0", "1.0.0-beta", "v1.0.0", ".1.0", "1.0.", "01.0.0",
                                "1.1234567890.0"}) {
        CHECK(!manifest("\"version\": \"" + std::string(version) + "\", \"api\": 1"));
        CHECK_EQ(error, std::string("version must be MAJOR.MINOR.PATCH"));
    }
    CHECK(!manifest("\"api\": 1"));
    // permissions is reserved: asking for any is refused until the host grants one.
    CHECK(!manifest("\"version\": \"1.0.0\", \"api\": 1, \"permissions\": [\"network\"]"));
    CHECK_EQ(error, std::string("permissions are not supported yet"));
    CHECK(!manifest("\"version\": \"1.0.0\", \"api\": 1, \"permissions\": \"network\""));
    // name maps language tags to labels; "en" is required and stands in for a missing one.
    auto named = [&](const std::string& name) {
        std::ofstream(dir + "/manifest.json")
            << "{\"id\": \"example.counter\", \"version\": \"1.0.0\", \"api\": 1, \"name\": " << name << "}";
        return wasm::readPackage("/data/apps/example.counter", package, error);
    };
    CHECK(named(R"({"en": "Tally"})"));
    CHECK_EQ(package.nameEn, std::string("Tally"));
    CHECK_EQ(package.nameZh, std::string("Tally"));
    CHECK(named(R"({"en": "Tally", "zh": "计数", "pt-BR": "Contador", "zh-Hant": "計數"})"));
    CHECK_EQ(package.nameZh, std::string("计数"));
    // Simplified Chinese under a longer tag; "zh" itself, then a Hans script, then a region.
    CHECK(named(R"({"en": "Tally", "zh-Hant": "計數", "zh-CN": "计数"})"));
    CHECK_EQ(package.nameZh, std::string("计数"));
    CHECK(named(R"({"en": "Tally", "zh-cn": "地区", "zh-Hans": "简体"})"));
    CHECK_EQ(package.nameZh, std::string("简体"));
    CHECK(named(R"({"en": "Tally", "zh-Hans-SG": "简体", "zh": "中文"})"));
    CHECK_EQ(package.nameZh, std::string("中文"));
    CHECK(named(R"({"en": "Tally", "zh-TW": "計數", "zh-Hant": "計數"})"));
    CHECK_EQ(package.nameZh, std::string("Tally"));
    for (const char* name : {R"({"zh": "计数"})", R"({"en": ""})", R"({"en": "a", "zh": ""})", R"({"en": 1})",
                             R"({"en": "a", "zh": 1})", R"({"en": "a", "EN": "a"})", R"({"en": "a", "e": "a"})",
                             R"({"en": "a", "zh-": "a"})", R"({"en": "a", "zh_CN": "a"})", R"("Tally")",
                             R"({"en": "0123456789012345678901234567890123456789012345678"})"}) {
        CHECK(!named(name));
        CHECK_EQ(error.rfind("name must map", 0), size_t{0});
    }
    std::ofstream(dir + "/manifest.json") << "not json";
    CHECK(!wasm::readPackage("/data/apps/example.counter", package, error));
    stdfs::remove(dir + "/icon.pbm");
    CHECK(!manifest("\"version\": \"1.0.0\", \"api\": 1"));
    CHECK_EQ(error, std::string("icon.pbm must be a 30 x 30 binary PBM"));
}

TEST(wasm_ids_have_a_dot) {
    for (const char* id : {"owner.app", "a.b", "my-co.app-2", "a.b.c", "x2.y", "2048.game", "owner.v2",
                           "abcdefghijklmnop.abcdefghijklmno"}) {
        CHECK(core::validAppId(id));
    }
    // The last part is never digits only, which keeps <id>.<number> apart from ids.
    for (const char* id : {"", "counter", ".app", "owner.", "owner..app", "Owner.app", "owner.app_1", "owner app.x",
                           "owner/app.x", "abcdefghijklmnop.abcdefghijklmnop", "owner.2048", "owner.app.3"}) {
        CHECK(!core::validAppId(id));
    }
    // Built-in apps have no dot, so no installed app can take one's id.
    for (const sys::AppInfo& app : sys::apps()) CHECK(std::strchr(app.id, '.') == nullptr);
}

TEST(wasm_pbm_is_parsed_strictly) {
    auto pbm = [](std::string header, size_t bytes) {
        std::vector<uint8_t> file(header.begin(), header.end());
        file.resize(file.size() + bytes, 0xFF);
        return file;
    };
    std::vector<uint8_t> bits;
    CHECK(wasm::parsePbm(pbm("P4\n30 30\n", 120), 30, 30, bits));
    CHECK_EQ(bits.size(), size_t{120});
    CHECK(wasm::parsePbm(pbm("P4 # made by hand\n30\n30 ", 120), 30, 30, bits));
    CHECK(!wasm::parsePbm(pbm("P4\n30 30\n", 119), 30, 30, bits));
    CHECK(!wasm::parsePbm(pbm("P4\n30 30\n", 121), 30, 30, bits));
    CHECK(!wasm::parsePbm(pbm("P4\n29 30\n", 120), 30, 30, bits));
    CHECK(!wasm::parsePbm(pbm("P1\n30 30\n", 120), 30, 30, bits));
    CHECK(!wasm::parsePbm(pbm("P4\n30", 0), 30, 30, bits));
    CHECK(!wasm::parsePbm(pbm("P4\n99999999999 30\n", 120), 30, 30, bits));
    CHECK(!wasm::parsePbm({}, 30, 30, bits));
}
