#include "wasm/runtime.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <utility>

#include "core/l10n.h"
#include "hal/device.h"
#include "wasm_export.h"

namespace wasm {

namespace {

// Modules, instances and the runtime's own structures come out of this one
// pool, in PSRAM. Linear memory is mapped on its own (os_mmap, also PSRAM on
// the board), bounded by kMaxMemoryPages. The pool holds two launches: opening
// another installed app launches it while the old launch lives on until the
// shell's next tick (on the simulator, where sys::compute runs inline, the new
// one is loaded by then). A change of language keeps the app and its launch.
// On the board one launch of the largest module measured 337 KB (1450
// functions); switching between two such apps peaked at 338 KB in one run,
// but nothing bounds the overlap except when the next tick comes. The host,
// with 64-bit pointers, needs about 1.5 times as much.
// Compiles run on hal::compute's task, one at a time unless it fell back to the
// workers, and one a newer launch made stale is skipped. Measured on the host
// (wasm_test): a launch takes about 4 times its code plus about 180 bytes a
// function, so a module of kMaxModuleBytes takes 270 KB as 250 functions and
// 500 KB as 1500; two of those fit. Past about 1700 functions a second launch no longer fits (opening
// it straight from another such app can then fail), and past about 4500 one
// does not load at all.
constexpr size_t kPoolBytes = 1024 * 1024;
constexpr int kMaxLogLines = 16;  // per call: the log goes to a serial port on the board

bool initRuntime();

}  // namespace

// The imports. Each finds its App through the instance's custom data. WAMR has
// already checked that every pointer and length ('*~' in the signature) lies in
// the app's memory, so the text can be copied as is.
struct Natives {
    static App& app(wasm_exec_env_t env) {
        return *static_cast<App*>(wasm_runtime_get_custom_data(wasm_runtime_get_module_inst(env)));
    }
    static void fail(wasm_exec_env_t env, const std::string& why) {
        wasm_runtime_set_exception(wasm_runtime_get_module_inst(env), why.c_str());
    }
    static bool text(wasm_exec_env_t env, const char* s, uint32_t len, std::string& out) {
        if (len > kMaxTextBytes) {
            fail(env, "text longer than " + std::to_string(kMaxTextBytes) + " bytes");
            return false;
        }
        out.assign(s, len);
        return true;
    }
    static Page* page(wasm_exec_env_t env) {
        Page* page = app(env).page_;
        if (page == nullptr) fail(env, "screen content outside rlcd_build");
        return page;
    }
    static bool request(wasm_exec_env_t env, Request r) {
        if (app(env).page_ != nullptr) {
            fail(env, "navigation inside rlcd_build");
            return false;
        }
        std::vector<Request>& requests = app(env).requests_;
        if (requests.size() >= kMaxRequests) {
            fail(env, "too many navigation requests in one call");
            return false;
        }
        requests.push_back(r);
        return true;
    }

    static void title(wasm_exec_env_t env, const char* s, uint32_t len) {
        if (Page* p = page(env)) text(env, s, len, p->title);
    }
    static void section(wasm_exec_env_t env, const char* header, uint32_t headerLen, const char* footer,
                        uint32_t footerLen) {
        Page* p = page(env);
        if (p == nullptr) return;
        if (p->sections.size() >= kMaxSections) {
            return fail(env, "more than " + std::to_string(kMaxSections) + " sections");
        }
        SectionSpec s;
        if (!text(env, header, headerLen, s.header) || !text(env, footer, footerLen, s.footer)) return;
        p->sections.push_back(std::move(s));
    }
    static void row(wasm_exec_env_t env, int32_t id, const char* title, uint32_t titleLen, const char* value,
                    uint32_t valueLen, int32_t accessory) {
        Page* p = page(env);
        if (p == nullptr) return;
        App& a = app(env);
        if (a.rows_ >= kMaxRows) return fail(env, "more than " + std::to_string(kMaxRows) + " rows");
        if (accessory < 0 || accessory > static_cast<int32_t>(Accessory::Checkmark)) {
            return fail(env, "unknown row accessory");
        }
        RowSpec r{.id = id, .title = {}, .value = {}, .accessory = static_cast<Accessory>(accessory)};
        if (!text(env, title, titleLen, r.title) || !text(env, value, valueLen, r.value)) return;
        // Rows before any section go into an untitled one, as in ui::ListBuilder.
        if (p->sections.empty()) p->sections.emplace_back();
        p->sections.back().rows.push_back(std::move(r));
        ++a.rows_;
    }
    static void push(wasm_exec_env_t env, int32_t screen) { request(env, {Request::Kind::Push, screen}); }
    static void pop(wasm_exec_env_t env) { request(env, {Request::Kind::Pop, 0}); }
    static void reload(wasm_exec_env_t env) { request(env, {Request::Kind::Reload, 0}); }

    static int32_t language(wasm_exec_env_t) { return core::language() == core::Language::English ? 1 : 0; }
    // Lines past kMaxLogLines in one call are dropped.
    static void log(wasm_exec_env_t env, const char* s, uint32_t len) {
        std::string line;
        if (text(env, s, len, line) && app(env).logs_++ < kMaxLogLines) {
            std::fprintf(stderr, "wasm: %s\n", line.c_str());
        }
    }
};

namespace {

// WAMR keeps pointers to these tables.
NativeSymbol kUi[] = {
    {"title", reinterpret_cast<void*>(Natives::title), "(*~)", nullptr},
    {"section", reinterpret_cast<void*>(Natives::section), "(*~*~)", nullptr},
    {"row", reinterpret_cast<void*>(Natives::row), "(i*~*~i)", nullptr},
    {"push", reinterpret_cast<void*>(Natives::push), "(i)", nullptr},
    {"pop", reinterpret_cast<void*>(Natives::pop), "()", nullptr},
    {"reload", reinterpret_cast<void*>(Natives::reload), "()", nullptr},
};
NativeSymbol kSys[] = {
    {"language", reinterpret_cast<void*>(Natives::language), "()i", nullptr},
    {"log", reinterpret_cast<void*>(Natives::log), "(*~)", nullptr},
};

// Once it succeeds. A pool that could not be had (PSRAM was short) is tried
// again at the next launch. Locked: App::load can run on any thread.
bool initRuntime() {
    static std::mutex mutex;
    static bool ready = false;
    // Never freed: an app still open when the program ends is destroyed after
    // every function-local static, this one included.
    static void* pool = nullptr;
    std::lock_guard lock(mutex);
    if (ready) return true;
    if (pool == nullptr) pool = hal::sys::allocLarge(kPoolBytes);
    if (pool == nullptr) return false;
    RuntimeInitArgs args{};
    args.mem_alloc_type = Alloc_With_Pool;
    args.mem_alloc_option.pool.heap_buf = pool;
    args.mem_alloc_option.pool.heap_size = kPoolBytes;
    if (!wasm_runtime_full_init(&args)) return false;
    wasm_runtime_set_log_level(WASM_LOG_LEVEL_ERROR);
    if (!wasm_runtime_register_natives("rlcd_ui_v1", kUi, sizeof kUi / sizeof kUi[0]) ||
        !wasm_runtime_register_natives("rlcd_sys_v1", kSys, sizeof kSys / sizeof kSys[0])) {
        wasm_runtime_destroy();
        return false;
    }
    ready = true;
    return true;
}

// WebAssembly LEB128, at most 32 bits. False past `end` or on a longer encoding.
bool readU32(const uint8_t*& p, const uint8_t* end, uint32_t& out) {
    out = 0;
    for (int shift = 0; shift < 35; shift += 7) {
        if (p >= end) return false;
        uint8_t byte = *p++;
        out |= static_cast<uint32_t>(byte & 0x7F) << shift;
        if ((byte & 0x80) == 0) return true;
    }
    return false;
}

// Looks at the sections WAMR acts on while it instantiates, before it does.
// A start function would run there with no instruction budget and before the
// imports can find their App, and a memory's initial size is not bounded by
// max_memory_pages. A malformed module passes here and fails in the loader.
bool checkSections(const std::vector<uint8_t>& bytes, std::string& error) {
    const uint8_t* p = bytes.data() + std::min<size_t>(8, bytes.size());
    const uint8_t* end = bytes.data() + bytes.size();
    while (p < end) {
        uint8_t id = *p++;
        uint32_t size = 0;
        if (!readU32(p, end, size) || size > static_cast<size_t>(end - p)) return true;
        const uint8_t* body = p;
        p += size;
        if (id == 8) {
            error = "module has a start function";
            return false;
        }
        uint32_t count = 0, flags = 0, initial = 0;
        if (id == 5 && readU32(body, p, count) && count > 0 && readU32(body, p, flags) &&
            readU32(body, p, initial) && initial > kMaxMemoryPages) {
            error = "memory larger than " + std::to_string(kMaxMemoryPages) + " pages";
            return false;
        }
    }
    return true;
}

// Whether `name` is an exported function taking `params` i32 and returning nothing.
bool hasExport(wasm_module_inst_t instance, const char* name, uint32_t params) {
    wasm_function_inst_t f = wasm_runtime_lookup_function(instance, name);
    if (f == nullptr || wasm_func_get_param_count(f, instance) != params ||
        wasm_func_get_result_count(f, instance) != 0) {
        return false;
    }
    wasm_valkind_t types[4];
    wasm_func_get_param_types(f, instance, types);
    for (uint32_t i = 0; i < params; ++i) {
        if (types[i] != WASM_I32) return false;
    }
    return true;
}

}  // namespace

std::unique_ptr<App> App::compile(std::vector<uint8_t> bytes, std::string& error) {
    if (!initRuntime()) {
        error = "runtime did not start";
        return nullptr;
    }
    if (bytes.empty() || bytes.size() > kMaxModuleBytes) {
        error = "module empty or larger than " + std::to_string(kMaxModuleBytes / 1024) + " KiB";
        return nullptr;
    }
    if (!checkSections(bytes, error)) return nullptr;
    std::unique_ptr<App> app(new App());
    app->bytes_ = std::move(bytes);
    char why[128] = "";
    app->module_ = wasm_runtime_load(app->bytes_.data(), static_cast<uint32_t>(app->bytes_.size()), why, sizeof why);
    if (app->module_ == nullptr) {
        error = why;
        return nullptr;
    }
    // WAMR loads a module whose imports do not resolve and fails only when one
    // is called. An app that needs what this system does not have (a newer API)
    // fails here instead, and so does one that imports a memory, table or global.
    for (int32_t i = 0, n = wasm_runtime_get_import_count(app->module_); i < n; ++i) {
        wasm_import_t import{};
        wasm_runtime_get_import_type(app->module_, i, &import);
        if (import.kind != WASM_IMPORT_EXPORT_KIND_FUNC || !import.linked) {
            error = std::string("unknown import ") + import.module_name + "." + import.name;
            return nullptr;
        }
    }
    // WAMR would also run these exports while it instantiates: the first
    // always, the second when it is built with bulk memory (wasm/wamr_config.h).
    for (int32_t i = 0, n = wasm_runtime_get_export_count(app->module_); i < n; ++i) {
        wasm_export_t exported{};
        wasm_runtime_get_export_type(app->module_, i, &exported);
        if (std::strcmp(exported.name, "__post_instantiate") == 0 ||
            std::strcmp(exported.name, "__wasm_call_ctors") == 0) {
            error = std::string("module exports ") + exported.name;
            return nullptr;
        }
    }
    return app;
}

bool App::instantiate(std::string& error) {
    char why[128] = "";
    InstantiationArgs args{};
    args.default_stack_size = kStackBytes;
    args.host_managed_heap_size = 0;  // the app manages its own memory
    args.max_memory_pages = kMaxMemoryPages;
    instance_ = wasm_runtime_instantiate_ex(module_, &args, why, sizeof why);
    if (instance_ == nullptr) {
        error = why;
        return false;
    }
    if (!hasExport(instance_, "rlcd_build", 1) || !hasExport(instance_, "rlcd_event", 3)) {
        error = "missing rlcd_build(i32) or rlcd_event(i32, i32, i32)";
        return false;
    }
    env_ = wasm_runtime_create_exec_env(instance_, kStackBytes);
    if (env_ == nullptr) {
        error = "no memory for the app's stack";
        return false;
    }
    wasm_runtime_set_custom_data(instance_, this);
    return true;
}

std::unique_ptr<App> App::load(std::vector<uint8_t> bytes, std::string& error) {
    std::unique_ptr<App> app = compile(std::move(bytes), error);
    if (app == nullptr || !app->instantiate(error)) return nullptr;
    return app;
}

App::~App() {
    if (env_ != nullptr) wasm_runtime_destroy_exec_env(env_);
    if (instance_ != nullptr) wasm_runtime_deinstantiate(instance_);
    if (module_ != nullptr) wasm_runtime_unload(module_);
}

bool App::call(const char* name, uint32_t argc, uint32_t* argv) {
    if (stopped()) return false;
    wasm_function_inst_t f = wasm_runtime_lookup_function(instance_, name);
    logs_ = 0;
    // The budget is per call, so an app that loops forever stops within one.
    wasm_runtime_set_instruction_count_limit(env_, kCallBudget);
    if (!wasm_runtime_call_wasm(env_, f, argc, argv)) {
        const char* why = wasm_runtime_get_exception(instance_);
        // WAMR prefixes its messages with "Exception: ".
        error_ = why != nullptr && *why != '\0' ? why : "stopped";
        if (error_.rfind("Exception: ", 0) == 0) error_.erase(0, 11);
        requests_.clear();
        return false;
    }
    return true;
}

bool App::build(int32_t screen, Page& out) {
    out = Page{};
    page_ = &out;
    rows_ = 0;
    uint32_t argv[1] = {static_cast<uint32_t>(screen)};
    bool ok = call("rlcd_build", 1, argv);
    page_ = nullptr;
    if (!ok) out = Page{};
    return ok;
}

bool App::event(int32_t screen, int32_t id, int32_t value) {
    uint32_t argv[3] = {static_cast<uint32_t>(screen), static_cast<uint32_t>(id), static_cast<uint32_t>(value)};
    return call("rlcd_event", 3, argv);
}

std::vector<Request> App::takeRequests() {
    return std::exchange(requests_, {});
}

}  // namespace wasm
