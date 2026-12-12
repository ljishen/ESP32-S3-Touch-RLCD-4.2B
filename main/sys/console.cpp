#include "sys/console.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <map>
#include <vector>

#include "core/base64.h"
#include "hal/device.h"
#include "hal/hal.h"
#include "sys/runtime.h"
#include "sys/ui_loop.h"
#include "ui/animation.h"

namespace sys::console {

namespace {

constexpr uint32_t kTapMs = 60;
constexpr uint32_t kSwipeMs = 300;
constexpr uint32_t kSampleMs = 10;      // spacing of synthetic touch samples
constexpr uint32_t kDragPauseMs = 120;  // a drag rests before lifting, so it carries no flick

std::map<std::string, Handler, std::less<>>& commands() {
    static std::map<std::string, Handler, std::less<>> table;
    return table;
}

std::vector<std::function<void(Fields&)>>& stateHooks() {
    static std::vector<std::function<void(Fields&)>> hooks;
    return hooks;
}

uint32_t crc32(const uint8_t* data, size_t length) {
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < length; ++i) {
        crc ^= data[i];
        for (int bit = 0; bit < 8; ++bit) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

// Schedules a touch sample `delayMs` from `t0`. The sample carries its scheduled
// time, not the time the timer happened to run, so velocities come out the same
// whether the loop is on time or a frame late.
void touchAt(uint32_t t0, uint32_t delayMs, bool down, int x, int y) {
    hal::touch::Sample sample{down, static_cast<int16_t>(x), static_cast<int16_t>(y), t0 + delayMs};
    if (delayMs == 0) {
        hal::touch::inject(sample);
    } else {
        sys::after(delayMs, [sample] { hal::touch::inject(sample); });
    }
}

void okAfter(Writer& out, uint32_t ms) {
    char reply[32];
    std::snprintf(reply, sizeof reply, "OK %u", static_cast<unsigned>(ms));
    out.line(reply);
}

bool parseInts(const Args& args, size_t first, size_t count, int* out) {
    if (args.size() < first + count) return false;
    for (size_t i = 0; i < count; ++i) {
        if (!parseInt(args[first + i], out[i])) return false;
    }
    return true;
}

void cmdPing(const Args&, Writer& out) {
    out.line(std::string("PONG ") + hal::sys::version());
}

void cmdShot(const Args&, Writer& out) {
    // On the heap for the command's length (PSRAM on the board: it is large),
    // not a static that would hold internal RAM for good.
    std::vector<uint8_t> frame(hal::kScreenStride * hal::kScreenHeight);
    hal::display::readBack(frame.data());
    char header[48];
    std::snprintf(header, sizeof header, "SHOT %d %d %08x", hal::kScreenWidth, hal::kScreenHeight,
                  static_cast<unsigned>(crc32(frame.data(), frame.size())));
    out.line(header);
    for (int y = 0; y < hal::kScreenHeight; ++y) {
        out.line(core::base64Encode(frame.data() + y * hal::kScreenStride, hal::kScreenStride));
    }
    out.line("END");
}

void cmdTap(const Args& args, Writer& out) {
    int v[3] = {0, 0, static_cast<int>(kTapMs)};
    bool hold = args[0] == "hold";
    if (!parseInts(args, 1, hold ? 3 : 2, v) || v[2] < 0) {
        out.line(hold ? "ERR usage: hold X Y MS" : "ERR usage: tap X Y");
        return;
    }
    uint32_t t0 = hal::millis();
    touchAt(t0, 0, true, v[0], v[1]);
    touchAt(t0, static_cast<uint32_t>(v[2]), false, v[0], v[1]);
    okAfter(out, static_cast<uint32_t>(v[2]));
}

// swipe: the finger accelerates and lifts at speed, like a flick.
// drag: it eases in and out, then rests before lifting, so nothing coasts.
void cmdSwipe(const Args& args, Writer& out) {
    int v[5] = {0, 0, 0, 0, static_cast<int>(kSwipeMs)};
    bool drag = args[0] == "drag";
    if (!parseInts(args, 1, 4, v) || (args.size() > 5 && !parseInt(args[5], v[4])) || v[4] <= 0) {
        out.line(drag ? "ERR usage: drag X0 Y0 X1 Y1 [MS]" : "ERR usage: swipe X0 Y0 X1 Y1 [MS]");
        return;
    }
    uint32_t duration = static_cast<uint32_t>(v[4]);
    uint32_t steps = std::max<uint32_t>(1, duration / kSampleMs);
    uint32_t t0 = hal::millis();
    touchAt(t0, 0, true, v[0], v[1]);
    for (uint32_t i = 1; i <= steps; ++i) {
        float u = static_cast<float>(i) / steps;
        float p = drag ? ui::ease(ui::Curve::EaseInOut, u) : 1.0f - std::cos(u * 1.5707963f);
        touchAt(t0, i * kSampleMs, true, v[0] + static_cast<int>(std::lround((v[2] - v[0]) * p)),
                v[1] + static_cast<int>(std::lround((v[3] - v[1]) * p)));
    }
    uint32_t end = steps * kSampleMs + (drag ? kDragPauseMs : kSampleMs);
    touchAt(t0, end, false, v[2], v[3]);
    okAfter(out, end);
}

void cmdTouch(const Args& args, Writer& out) {
    int v[2];
    bool known = args.size() > 1 && (args[1] == "down" || args[1] == "move" || args[1] == "up");
    if (!known || !parseInts(args, 2, 2, v)) {
        out.line("ERR usage: touch down|move|up X Y");
        return;
    }
    touchAt(hal::millis(), 0, args[1] != "up", v[0], v[1]);
    okAfter(out, 0);
}

void cmdKey(const Args& args, Writer& out) {
    bool home = args.size() > 1 && args[1] == "home";
    bool side = args.size() > 1 && args[1] == "side";
    bool isLong = args.size() > 2 && args[2] == "long";
    if ((!home && !side) || (args.size() > 2 && !isLong)) {
        out.line("ERR usage: key home|side [long]");
        return;
    }
    hal::buttons::inject({home ? hal::buttons::Button::Home : hal::buttons::Button::Side,
                          isLong ? hal::buttons::Action::LongPress : hal::buttons::Action::Press});
    okAfter(out, 0);
}

void cmdPerf(const Args& args, Writer& out) {
    if (args.size() > 1 && args[1] == "reset") {
        resetFrameStats();
        out.line("OK");
        return;
    }
    const FrameStats& s = frameStats();
    uint32_t n = std::max<uint32_t>(1, s.frames);
    Fields f;
    f.number("frames", s.frames);
    f.number("draw_us", s.drawUs);
    f.number("present_us", s.presentUs);
    f.number("draw_avg_us", static_cast<long long>(s.totalDrawUs / n));
    f.number("present_avg_us", static_cast<long long>(s.totalPresentUs / n));
    f.number("draw_max_us", s.maxDrawUs);
    f.number("present_max_us", s.maxPresentUs);
    f.number("worst_frame_us", s.worstFrameUs);
    out.line("PERF {" + f.json() + "}");
}

void cmdState(const Args&, Writer& out) {
    Fields f;
    f.flag("animating", ui::animator::active());
    f.flag("touched", touching());
    f.flag("dark", darkMode());
    f.number("uptime_ms", hal::millis());
    f.number("heap", static_cast<long long>(hal::sys::heap().internalFree));
    for (const auto& hook : stateHooks()) hook(f);
    out.line("STATE {" + f.json() + "}");
}

void registerBuiltins() {
    static bool done = false;
    if (done) return;
    done = true;
    auto& table = commands();
    // emplace: a command registered earlier by other code wins over the built-in.
    table.emplace("ping", cmdPing);
    table.emplace("shot", cmdShot);
    table.emplace("tap", cmdTap);
    table.emplace("hold", cmdTap);
    table.emplace("swipe", cmdSwipe);
    table.emplace("drag", cmdSwipe);
    table.emplace("touch", cmdTouch);
    table.emplace("key", cmdKey);
    table.emplace("perf", cmdPerf);
    table.emplace("state", cmdState);
}

}  // namespace

bool parseInt(std::string_view text, int& out) {
    if (text.empty()) return false;
    size_t i = text[0] == '-' ? 1 : 0;
    // Ten digits cover a current epoch; the range check below rejects what does not fit.
    if (i == text.size() || text.size() - i > 10) return false;
    int64_t value = 0;
    for (; i < text.size(); ++i) {
        if (text[i] < '0' || text[i] > '9') return false;
        value = value * 10 + (text[i] - '0');
    }
    if (value > INT32_MAX) return false;
    out = static_cast<int>(text[0] == '-' ? -value : value);
    return true;
}

void Fields::key(std::string_view key) {
    if (!json_.empty()) json_ += ',';
    json_ += '"';
    json_ += key;
    json_ += "\":";
}

void Fields::number(std::string_view k, long long value) {
    key(k);
    json_ += std::to_string(value);
}

void Fields::flag(std::string_view k, bool value) {
    key(k);
    json_ += value ? "true" : "false";
}

void Fields::text(std::string_view k, std::string_view value) {
    key(k);
    json_ += '"';
    for (char ch : value) {
        if (ch == '"' || ch == '\\') {
            json_ += '\\';
            json_ += ch;
        } else if (static_cast<unsigned char>(ch) < 0x20) {
            char escaped[8];
            std::snprintf(escaped, sizeof escaped, "\\u%04x", ch);
            json_ += escaped;
        } else {
            json_ += ch;
        }
    }
    json_ += '"';
}

void registerCommand(std::string name, Handler handler) {
    commands()[std::move(name)] = std::move(handler);
}

void addStateHook(std::function<void(Fields&)> hook) {
    stateHooks().push_back(std::move(hook));
}

void feed(const char* line, Writer& out) {
    registerBuiltins();
    std::string_view rest(line);
    Args args;
    while (true) {
        size_t start = rest.find_first_not_of(" \t\r\n");
        if (start == std::string_view::npos) break;
        size_t end = rest.find_first_of(" \t\r\n", start);
        args.push_back(rest.substr(start, end == std::string_view::npos ? end : end - start));
        if (end == std::string_view::npos) break;
        rest.remove_prefix(end);
    }
    if (args.empty()) return;
    auto it = commands().find(args[0]);
    if (it == commands().end()) {
        out.line("ERR unknown command: " + std::string(args[0]));
        return;
    }
    Handler handler = it->second;  // a handler may register commands
    handler(args, out);
}

}  // namespace sys::console
