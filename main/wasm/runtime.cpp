#include "wasm/runtime.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <new>
#include <string>
#include <string_view>
#include <utility>

#include "core/l10n.h"
#include "hal/device.h"
#include "hal/hal.h"
#include "wasm_export.h"

namespace wasm {

namespace {

// Modules, instances and the runtime's own structures come out of this one
// pool, in PSRAM. Linear memory is mapped on its own (os_mmap, also PSRAM on
// the board), bounded by kMaxMemoryPages. The pool holds two launches: opening
// another installed app launches it while the old launch lives on until the
// shell's next tick (on the simulator, where sys::compute runs inline, the new
// one is loaded by then). A change of language keeps the app and its launch.
// On the board one launch of a 64 KiB module of 1450 functions measured
// 337 KB, and switching between two such apps peaked at 338 KB in one run,
// but nothing bounds the overlap except when the next tick comes. The host,
// with 64-bit pointers, needs about 1.5 times as much, so its pool is larger.
// Compiles run on hal::compute's task, one at a time unless it fell back to the
// workers, and one a newer launch made stale is skipped. Measured on the host
// (wasm_test), a module of kMaxModuleBytes takes 1.0 MB to launch as 1000
// functions and 1.55 MB as 4000 (1.87 MB as 5800: about 180 bytes more a
// function), and by the ratio above about two thirds of that on the board.
// Two launches of either of the first two fit. On the board one launch of such a module of 4000 functions took
// 1,089,808 bytes, and six switches between two of them peaked at that. The
// pool is taken at boot (startRuntime) and kept, so PSRAM's floor of 4 MiB
// (4,194,304 bytes, tests/board) holds with it: over those switches the least
// free was 4,257,408 bytes at this size, and 4,188,324 at 2.25 MiB.
constexpr size_t kPoolBytes = (sizeof(void*) == 8 ? 3 : 2) * 1120 * 1024;
constexpr int kMaxLogLines = 16;  // per call: the log goes to a serial port on the board

bool initRuntime();

}  // namespace

bool startRuntime() { return initRuntime(); }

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
        if (app(env).in_ == App::In::Visible && r.kind != Request::Kind::Reload) {
            fail(env, "navigation inside rlcd_visible");
            return false;
        }
        std::vector<Request>& requests = app(env).requests_;
        // Describing the screen again once is enough, however often it was asked for.
        if (r.kind == Request::Kind::Reload && !requests.empty() && requests.back().kind == r.kind) return true;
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
    static void addRow(wasm_exec_env_t env, RowSpec r, const char* title, uint32_t titleLen, const char* value,
                       uint32_t valueLen, int32_t accessory) {
        Page* p = page(env);
        if (p == nullptr) return;
        App& a = app(env);
        if (a.rows_ >= kMaxRows) return fail(env, "more than " + std::to_string(kMaxRows) + " rows");
        if (accessory < 0 || accessory > static_cast<int32_t>(Accessory::Checkmark)) {
            return fail(env, "unknown row accessory");
        }
        r.accessory = static_cast<Accessory>(accessory);
        if (!text(env, title, titleLen, r.title) || !text(env, value, valueLen, r.value)) return;
        // Rows before any section go into an untitled one, as in ui::ListBuilder.
        if (p->sections.empty()) p->sections.emplace_back();
        p->sections.back().rows.push_back(std::move(r));
        ++a.rows_;
    }
    static void row(wasm_exec_env_t env, int32_t id, const char* title, uint32_t titleLen, const char* value,
                    uint32_t valueLen, int32_t accessory) {
        addRow(env, {.id = id}, title, titleLen, value, valueLen, accessory);
    }
    static void row2(wasm_exec_env_t env, int32_t id, int32_t icon, const char* title, uint32_t titleLen,
                     const char* subtitle, uint32_t subtitleLen, const char* value, uint32_t valueLen,
                     int32_t accessory) {
        if (page(env) == nullptr) return;
        if (icon < 0 || icon > kIcons) return fail(env, "unknown row icon");
        RowSpec r{.id = id, .icon = icon};
        if (!text(env, subtitle, subtitleLen, r.subtitle)) return;
        addRow(env, std::move(r), title, titleLen, value, valueLen, accessory);
    }

    // A question: one at a time, asked once the call has returned.
    static int32_t ask(wasm_exec_env_t env, Question q) {
        App& a = app(env);
        if (a.page_ != nullptr || a.in_ == App::In::Visible) {
            fail(env, "question inside rlcd_build or rlcd_visible");
            return 0;
        }
        if (a.asking_) return 0;
        a.asking_ = true;
        a.question_ = std::move(q);
        return 1;
    }
    static int32_t confirm(wasm_exec_env_t env, int32_t tag, const char* title, uint32_t titleLen,
                           const char* message, uint32_t messageLen, const char* ok, uint32_t okLen,
                           int32_t destructive) {
        Question q{.kind = Question::Kind::Confirm, .tag = tag, .destructive = destructive != 0};
        if (!text(env, title, titleLen, q.title) || !text(env, message, messageLen, q.message) ||
            !text(env, ok, okLen, q.text)) {
            return 0;
        }
        return ask(env, std::move(q));
    }
    static int32_t menu(wasm_exec_env_t env, int32_t tag, const char* title, uint32_t titleLen, const char* options,
                        uint32_t optionsLen) {
        Question q{.kind = Question::Kind::Menu, .tag = tag};
        if (!text(env, title, titleLen, q.title)) return 0;
        // Each option is a text of its own.
        std::string_view all(options, optionsLen);
        for (size_t start = 0;;) {
            size_t end = std::min(all.find('\n', start), all.size());
            std::string option;
            if (!text(env, all.data() + start, static_cast<uint32_t>(end - start), option)) return 0;
            if (option.empty() || q.options.size() >= kMaxMenuOptions) {
                fail(env, "a menu has 1 to " + std::to_string(kMaxMenuOptions) + " options, none empty");
                return 0;
            }
            q.options.push_back(std::move(option));
            if (end == all.size()) break;
            start = end + 1;
        }
        return ask(env, std::move(q));
    }
    static int32_t input(wasm_exec_env_t env, int32_t tag, const char* title, uint32_t titleLen, const char* initial,
                         uint32_t initialLen, int32_t maxBytes) {
        Question q{.kind = Question::Kind::Input, .tag = tag};
        if (maxBytes < 1 || static_cast<size_t>(maxBytes) > kMaxTextBytes) {
            fail(env, "input max must be 1 to " + std::to_string(kMaxTextBytes));
            return 0;
        }
        q.maxBytes = static_cast<size_t>(maxBytes);
        if (!text(env, title, titleLen, q.title) || !text(env, initial, initialLen, q.text)) return 0;
        return ask(env, std::move(q));
    }
    static int32_t answerText(wasm_exec_env_t env, char* buf, uint32_t cap) {
        App& a = app(env);
        if (a.in_ != App::In::Answer) {
            fail(env, "answer_text outside rlcd_answer");
            return 0;
        }
        size_t n = std::min<size_t>(cap, a.answerText_.size());
        std::memcpy(buf, a.answerText_.data(), n);
        return static_cast<int32_t>(n);
    }

    static bool storage(wasm_exec_env_t env) {
        if (app(env).storageCalls_++ < kMaxStorageCalls) return true;
        fail(env, "more than " + std::to_string(kMaxStorageCalls) + " saves and loads in one call");
        return false;
    }
    static int32_t save(wasm_exec_env_t env, const uint8_t* data, uint32_t len) {
        App& a = app(env);
        if (!storage(env) || len > kMaxSaveBytes || !a.services_.save) return 0;
        bool framed = a.in_ == App::In::Frame || a.in_ == App::In::Touch || a.in_ == App::In::CanvasBuild;
        uint32_t now = hal::millis();
        if (framed && a.frameSaved_ && now - a.lastFrameSaveMs_ < kFrameSaveIntervalMs) return 0;
        std::vector<uint8_t> bytes(data, data + len);
        if (!a.services_.save(bytes)) return 0;
        a.saved_ = std::move(bytes);
        if (framed) {
            a.frameSaved_ = true;
            a.lastFrameSaveMs_ = now;
        }
        return 1;
    }
    static int32_t load(wasm_exec_env_t env, uint8_t* buf, uint32_t cap) {
        App& a = app(env);
        if (!storage(env)) return -1;
        if (std::vector<uint8_t> data; !a.saved_) {
            if (!a.services_.load || !a.services_.load(data)) return -1;
            a.saved_ = std::move(data);
        }
        std::memcpy(buf, a.saved_->data(), std::min<size_t>(cap, a.saved_->size()));
        return static_cast<int32_t>(a.saved_->size());
    }
    static void timer(wasm_exec_env_t env, int32_t ms) {
        App& a = app(env);
        if (!a.services_.timer) return;
        a.services_.timer(ms <= 0 ? 0 : std::max(kMinTimerMs, static_cast<uint32_t>(ms)));
    }
    static int32_t banner(wasm_exec_env_t env, const char* title, uint32_t titleLen, const char* message,
                          uint32_t messageLen) {
        App& a = app(env);
        std::string t, m;
        if (!text(env, title, titleLen, t) || !text(env, message, messageLen, m)) return 0;
        uint32_t now = hal::millis();
        if (!a.services_.banner || (a.bannered_ && now - a.lastBannerMs_ < kBannerIntervalMs)) return 0;
        a.bannered_ = true;
        a.lastBannerMs_ = now;
        a.services_.banner(std::move(t), std::move(m));
        return 1;
    }
    static void push(wasm_exec_env_t env, int32_t screen) { request(env, {Request::Kind::Push, screen}); }
    static void pop(wasm_exec_env_t env) { request(env, {Request::Kind::Pop, 0}); }
    static void reload(wasm_exec_env_t env) { request(env, {Request::Kind::Reload, 0}); }

    // Level 3: the canvas.
    static void canvas(wasm_exec_env_t env, int32_t flags) {
        Page* p = page(env);
        if (p == nullptr) return;
        if ((flags & ~kCanvasGuardExit) != 0) return fail(env, "unknown canvas flags");
        p->canvas = true;
        p->guardExit = (flags & kCanvasGuardExit) != 0;
    }
    static void frameEvery(wasm_exec_env_t env, int32_t beats) {
        if (beats < 1 || beats > kMaxFrameBeats) {
            return fail(env, "frame_every takes 1 to " + std::to_string(kMaxFrameBeats) + " beats");
        }
        app(env).frameBeats_ = beats;
    }
    // Rows of the canvas from `top` to `bottom` (exclusive), whatever the
    // columns: a shape off to the side is still walked row by row (gfx clips
    // lines and circles by rows only).
    static int64_t rowsOn(int64_t top, int64_t bottom) {
        return std::max<int64_t>(0, std::min<int64_t>(bottom, RLCD_CANVAS_HEIGHT) - std::max<int64_t>(top, 0));
    }
    // What the system will spend drawing `op`, as rlcd.h's RLCD_DRAW_NS_* count it.
    static uint64_t drawNs(const App& a, const DrawOp& op) {
        int64_t y = op.b, rows = 0, perRow = 0;
        switch (op.kind) {
        case DrawOp::Kind::Fill:
        case DrawOp::Kind::FrameRect:
            rows = op.c > 0 ? rowsOn(y, y + op.d) : 0, perRow = RLCD_DRAW_NS_FILL_ROW;
            break;
        case DrawOp::Kind::Line:
            rows = rowsOn(std::min<int64_t>(y, op.d), std::max<int64_t>(y, op.d) + 1);
            perRow = RLCD_DRAW_NS_LINE_ROW;
            break;
        case DrawOp::Kind::Disc:
        case DrawOp::Kind::Ring:
            rows = rowsOn(y - op.c, y + op.c + 1);
            perRow = op.kind == DrawOp::Kind::Disc ? RLCD_DRAW_NS_DISC_ROW : RLCD_DRAW_NS_RING_ROW;
            break;
        case DrawOp::Kind::Text:
            rows = op.textLen, perRow = RLCD_DRAW_NS_TEXT_BYTE;
            break;
        case DrawOp::Kind::Sprite: {
            const App::SpriteSlot& slot = a.sprites_->slots[op.c];
            rows = rowsOn(y, y + slot.height);
            perRow = RLCD_DRAW_NS_SPRITE_ROW + int64_t{slot.width} * RLCD_DRAW_NS_SPRITE_PIXEL;
            break;
        }
        }
        return RLCD_DRAW_NS_CALL + static_cast<uint64_t>(rows * perRow);
    }
    // A drawing call: inside rlcd_frame, at most kMaxDrawCalls and
    // kFrameDrawBudgetNs, ink or paper.
    static bool draw(wasm_exec_env_t env, DrawOp op, int32_t color) {
        App& a = app(env);
        Drawing* draws = a.draws_;
        if (draws == nullptr) return fail(env, "drawing outside rlcd_frame"), false;
        if (draws->ops.size() >= kMaxDrawCalls) {
            return fail(env, "more than " + std::to_string(kMaxDrawCalls) + " drawing calls in a frame"), false;
        }
        if (color != kPaper && color != kInk) return fail(env, "unknown colour"), false;
        a.drawNs_ += drawNs(a, op);
        if (a.drawNs_ > kFrameDrawBudgetNs) {
            return fail(env, "drawing of a frame over " + std::to_string(kFrameDrawBudgetNs / 1'000'000) + " ms"), false;
        }
        op.ink = color == kInk;
        draws->ops.push_back(op);
        return true;
    }
    static void fill(wasm_exec_env_t env, int32_t x, int32_t y, int32_t w, int32_t h, int32_t color) {
        draw(env, {.kind = DrawOp::Kind::Fill, .a = x, .b = y, .c = w, .d = h}, color);
    }
    static void frameRect(wasm_exec_env_t env, int32_t x, int32_t y, int32_t w, int32_t h, int32_t color) {
        draw(env, {.kind = DrawOp::Kind::FrameRect, .a = x, .b = y, .c = w, .d = h}, color);
    }
    static void line(wasm_exec_env_t env, int32_t x0, int32_t y0, int32_t x1, int32_t y1, int32_t color) {
        draw(env, {.kind = DrawOp::Kind::Line, .a = x0, .b = y0, .c = x1, .d = y1}, color);
    }
    static void disc(wasm_exec_env_t env, int32_t cx, int32_t cy, int32_t r, int32_t color) {
        if (r > kMaxRadius) return fail(env, "radius over " + std::to_string(kMaxRadius));
        draw(env, {.kind = DrawOp::Kind::Disc, .a = cx, .b = cy, .c = r}, color);
    }
    static void ring(wasm_exec_env_t env, int32_t cx, int32_t cy, int32_t r, int32_t color) {
        if (r > kMaxRadius) return fail(env, "radius over " + std::to_string(kMaxRadius));
        draw(env, {.kind = DrawOp::Kind::Ring, .a = cx, .b = cy, .c = r}, color);
    }
    static void drawText(wasm_exec_env_t env, int32_t x, int32_t y, const char* s, uint32_t len, int32_t size,
                         int32_t color) {
        if (size < 0 || size >= kTextSizes) return fail(env, "unknown text size");
        std::string bytes;
        if (!text(env, s, len, bytes)) return;
        Drawing* draws = app(env).draws_;
        DrawOp op{.kind = DrawOp::Kind::Text, .size = static_cast<uint8_t>(size), .a = x, .b = y};
        if (draws != nullptr) {
            op.textAt = static_cast<uint32_t>(draws->text.size());
            op.textLen = static_cast<uint32_t>(bytes.size());
        }
        if (draw(env, op, color)) draws->text += bytes;
    }
    static void spriteSet(wasm_exec_env_t env, int32_t id, int32_t w, int32_t h, const uint8_t* bits,
                          uint32_t len) {
        App& a = app(env);
        if (id < 0 || id >= kMaxSprites) return fail(env, "sprite id " + std::to_string(id) + " out of range");
        if (w < 1 || h < 1 || w > kMaxSpriteSize || h > kMaxSpriteSize) {
            return fail(env, "sprite size out of 1 to " + std::to_string(kMaxSpriteSize));
        }
        if (len != static_cast<uint32_t>((w + 7) / 8 * h)) return fail(env, "sprite bits not (w + 7) / 8 * h bytes");
        if (a.sprites_ == nullptr) {
            a.sprites_.reset(new (std::nothrow) App::Sprites);
            if (a.sprites_ == nullptr) return fail(env, "no memory for sprites");
        }
        App::SpriteSlot& slot = a.sprites_->slots[id];
        // The frame's drawing is painted after it returns, with the bits as they
        // are then: a sprite set again after it was drawn would show the new
        // picture where the old one was drawn.
        if (a.draws_ != nullptr && slot.drawnInFrame == a.frames_) {
            return fail(env, "sprite " + std::to_string(id) + " set again after it was drawn in this frame");
        }
        std::memcpy(a.sprites_->bits[id], bits, len);
        slot.width = static_cast<uint16_t>(w);
        slot.height = static_cast<uint16_t>(h);
        slot.version = ++a.spriteVersion_;
    }
    static void sprite(wasm_exec_env_t env, int32_t id, int32_t x, int32_t y, int32_t color) {
        App& a = app(env);
        if (id < 0 || id >= kMaxSprites || a.sprites_ == nullptr || a.sprites_->slots[id].width == 0) {
            return fail(env, "sprite " + std::to_string(id) + " is not set");
        }
        App::SpriteSlot& slot = a.sprites_->slots[id];
        if (draw(env,
                 {.kind = DrawOp::Kind::Sprite, .a = x, .b = y, .c = id, .d = static_cast<int32_t>(slot.version),
                  .textAt = slot.width, .textLen = slot.height},
                 color)) {
            slot.drawnInFrame = a.frames_;
        }
    }
    static int32_t millis(wasm_exec_env_t) { return static_cast<int32_t>(hal::millis()); }
    static int32_t random(wasm_exec_env_t) {
        uint32_t bits = 0;
        hal::sys::random(&bits, sizeof bits);
        return static_cast<int32_t>(bits);
    }
    static int64_t time(wasm_exec_env_t env) {
        App& a = app(env);
        return a.services_.time ? a.services_.time() : 0;
    }
    static int32_t utcOffset(wasm_exec_env_t env, int64_t utc) {
        App& a = app(env);
        if (a.zoneCalls_++ >= kMaxZoneCalls) {
            fail(env, "asks for the time zone more than " + std::to_string(kMaxZoneCalls) + " times in one call");
            return 0;
        }
        constexpr int64_t kLatest = 253'402'300'799;  // the end of 9999: the calendar's year is an int
        return a.services_.utcOffset ? a.services_.utcOffset(std::clamp<int64_t>(utc, 0, kLatest)) : 0;
    }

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
NativeSymbol kUi2[] = {
    {"row2", reinterpret_cast<void*>(Natives::row2), "(ii*~*~*~i)", nullptr},
    {"confirm", reinterpret_cast<void*>(Natives::confirm), "(i*~*~*~i)i", nullptr},
    {"menu", reinterpret_cast<void*>(Natives::menu), "(i*~*~)i", nullptr},
    {"input", reinterpret_cast<void*>(Natives::input), "(i*~*~i)i", nullptr},
    {"answer_text", reinterpret_cast<void*>(Natives::answerText), "(*~)i", nullptr},
};
NativeSymbol kSys2[] = {
    {"save", reinterpret_cast<void*>(Natives::save), "(*~)i", nullptr},
    {"load", reinterpret_cast<void*>(Natives::load), "(*~)i", nullptr},
    {"timer", reinterpret_cast<void*>(Natives::timer), "(i)", nullptr},
    {"banner", reinterpret_cast<void*>(Natives::banner), "(*~*~)i", nullptr},
};
NativeSymbol kUi3[] = {
    {"canvas", reinterpret_cast<void*>(Natives::canvas), "(i)", nullptr},
    {"frame_every", reinterpret_cast<void*>(Natives::frameEvery), "(i)", nullptr},
    {"fill", reinterpret_cast<void*>(Natives::fill), "(iiiii)", nullptr},
    {"frame_rect", reinterpret_cast<void*>(Natives::frameRect), "(iiiii)", nullptr},
    {"line", reinterpret_cast<void*>(Natives::line), "(iiiii)", nullptr},
    {"disc", reinterpret_cast<void*>(Natives::disc), "(iiii)", nullptr},
    {"ring", reinterpret_cast<void*>(Natives::ring), "(iiii)", nullptr},
    {"text", reinterpret_cast<void*>(Natives::drawText), "(ii*~ii)", nullptr},
    {"sprite_set", reinterpret_cast<void*>(Natives::spriteSet), "(iii*~)", nullptr},
    {"sprite", reinterpret_cast<void*>(Natives::sprite), "(iiii)", nullptr},
};
NativeSymbol kSys3[] = {
    {"millis", reinterpret_cast<void*>(Natives::millis), "()i", nullptr},
    {"random", reinterpret_cast<void*>(Natives::random), "()i", nullptr},
    {"time", reinterpret_cast<void*>(Natives::time), "()I", nullptr},
    {"utc_offset", reinterpret_cast<void*>(Natives::utcOffset), "(I)i", nullptr},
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
        !wasm_runtime_register_natives("rlcd_sys_v1", kSys, sizeof kSys / sizeof kSys[0]) ||
        !wasm_runtime_register_natives("rlcd_ui_v2", kUi2, sizeof kUi2 / sizeof kUi2[0]) ||
        !wasm_runtime_register_natives("rlcd_sys_v2", kSys2, sizeof kSys2 / sizeof kSys2[0]) ||
        !wasm_runtime_register_natives("rlcd_ui_v3", kUi3, sizeof kUi3 / sizeof kUi3[0]) ||
        !wasm_runtime_register_natives("rlcd_sys_v3", kSys3, sizeof kSys3 / sizeof kSys3[0])) {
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
    char why[128] = "";
    // Freeable: WAMR copies what it would point to (data segments, names) into
    // the pool, and the file's bytes go when this returns. A module of
    // kMaxModuleBytes kept them in PSRAM while it ran, two of them while apps
    // switched: the least free PSRAM fell to 3.93 MB on the board.
    // wasm/wamr_config.h refuses to build with the options that need the file kept.
    LoadArgs args{};
    args.wasm_binary_freeable = true;
    app->module_ = wasm_runtime_load_ex(bytes.data(), static_cast<uint32_t>(bytes.size()), &args, why, sizeof why);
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
        std::string_view from = import.module_name;
        if (from.ends_with("_v2")) app->importLevel_ = std::max(app->importLevel_, 2);
        if (from.ends_with("_v3")) app->importLevel_ = 3;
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
    // The exports an app needs for what it imports, each checked as the
    // two above: found wrong at the call, it would stop the app then.
    bool asks = false, times = false, draws = false;
    for (int32_t i = 0, n = wasm_runtime_get_import_count(module_); i < n; ++i) {
        wasm_import_t import{};
        wasm_runtime_get_import_type(module_, i, &import);
        std::string_view name = import.name;
        if (std::string_view(import.module_name) == "rlcd_ui_v2") {
            asks = asks || name == "confirm" || name == "menu" || name == "input";
        }
        if (std::string_view(import.module_name) == "rlcd_sys_v2") times = times || name == "timer";
        if (std::string_view(import.module_name) == "rlcd_ui_v3") draws = draws || name == "canvas";
    }
    if (asks && !hasExport(instance_, "rlcd_answer", 2)) {
        error = "asks questions without rlcd_answer(i32, i32)";
        return false;
    }
    if (times && !hasExport(instance_, "rlcd_timer", 0)) {
        error = "sets a timer without rlcd_timer()";
        return false;
    }
    if (draws && !hasExport(instance_, "rlcd_frame", 2)) {
        error = "makes a canvas without rlcd_frame(i32, i32)";
        return false;
    }
    hasTouch_ = wasm_runtime_lookup_function(instance_, "rlcd_touch") != nullptr;
    if (hasTouch_ && !hasExport(instance_, "rlcd_touch", 4)) {
        error = "rlcd_touch must take (i32, i32, i32, i32)";
        return false;
    }
    hasVisible_ = wasm_runtime_lookup_function(instance_, "rlcd_visible") != nullptr;
    if (hasVisible_ && !hasExport(instance_, "rlcd_visible", 2)) {
        error = "rlcd_visible must take (i32, i32)";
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

bool App::call(In in, const char* name, uint32_t argc, uint32_t* argv, int budget) {
    if (stopped()) return false;
    wasm_function_inst_t f = wasm_runtime_lookup_function(instance_, name);
    logs_ = storageCalls_ = zoneCalls_ = 0;
    in_ = in;
    // The budget is per call, so an app that loops forever stops within one.
    wasm_runtime_set_instruction_count_limit(env_, budget);
    bool ok = wasm_runtime_call_wasm(env_, f, argc, argv);
    in_ = In::None;
    if (!ok) {
        const char* why = wasm_runtime_get_exception(instance_);
        // WAMR prefixes its messages with "Exception: ".
        error_ = why != nullptr && *why != '\0' ? why : "stopped";
        if (error_.rfind("Exception: ", 0) == 0) error_.erase(0, 11);
        requests_.clear();
        question_.reset();
        return false;
    }
    return true;
}

bool App::build(int32_t screen, Page& out, bool framed) {
    out = Page{};
    page_ = &out;
    rows_ = 0;
    uint32_t argv[1] = {static_cast<uint32_t>(screen)};
    bool ok = framed ? call(In::CanvasBuild, "rlcd_build", 1, argv, kFrameBudget) : call(In::Build, "rlcd_build", 1, argv);
    page_ = nullptr;
    if (!ok) out = Page{};
    return ok;
}

bool App::event(int32_t screen, int32_t id, int32_t value) {
    uint32_t argv[3] = {static_cast<uint32_t>(screen), static_cast<uint32_t>(id), static_cast<uint32_t>(value)};
    return call(In::Event, "rlcd_event", 3, argv);
}

bool App::answer(int32_t tag, int32_t choice, std::string text) {
    asking_ = false;
    answerText_ = std::move(text);
    uint32_t argv[2] = {static_cast<uint32_t>(tag), static_cast<uint32_t>(choice)};
    bool ok = call(In::Answer, "rlcd_answer", 2, argv);
    answerText_.clear();
    return ok;
}

bool App::timer() {
    return call(In::Timer, "rlcd_timer", 0, nullptr);
}

bool App::visible(int32_t screen, bool shown) {
    if (!hasVisible_) return !stopped();
    uint32_t argv[2] = {static_cast<uint32_t>(screen), shown ? 1u : 0u};
    return call(In::Visible, "rlcd_visible", 2, argv);
}

bool App::frame(int32_t screen, int32_t ms, Drawing& out) {
    out.ops.clear();
    out.text.clear();
    constexpr size_t kPsramBytes = 2048;  // CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL: from here on, PSRAM
    out.ops.reserve(kPsramBytes / sizeof(DrawOp) + 1);
    out.text.reserve(kPsramBytes);
    ++frames_;
    draws_ = &out;
    drawNs_ = 0;
    uint32_t argv[2] = {static_cast<uint32_t>(screen), static_cast<uint32_t>(ms)};
    bool ok = call(In::Frame, "rlcd_frame", 2, argv, kFrameBudget);
    draws_ = nullptr;
    if (!ok) out = {};
    return ok;
}

bool App::touch(int32_t screen, int32_t phase, int32_t x, int32_t y) {
    if (!hasTouch_) return !stopped();
    uint32_t argv[4] = {static_cast<uint32_t>(screen), static_cast<uint32_t>(phase), static_cast<uint32_t>(x),
                        static_cast<uint32_t>(y)};
    return call(In::Touch, "rlcd_touch", 4, argv, kFrameBudget);
}

App::Sprite App::sprite(int32_t id) const {
    if (id < 0 || id >= kMaxSprites || sprites_ == nullptr || sprites_->slots[id].width == 0) return {};
    return {sprites_->bits[id], sprites_->slots[id].width, sprites_->slots[id].height};
}

std::optional<Question> App::takeQuestion() {
    return std::exchange(question_, std::nullopt);
}

std::vector<Request> App::takeRequests() {
    return std::exchange(requests_, {});
}

}  // namespace wasm
