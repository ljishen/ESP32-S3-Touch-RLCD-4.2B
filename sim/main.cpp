// Simulator runner: the debug console on stdin/stdout over the host platform, with
// virtual time. Besides the console protocol it understands:
//   advance <ms>        step virtual time in 20 ms frames
//   shot <file.png>     write what the panel shows as a PNG
//   record <dir> <ms>   write one PNG per frame for the next <ms> of virtual time
//   settle on|off       whether a command is followed by running until the UI rests
//   time <epoch>        set the wall clock (UTC seconds)
//   quit
//   voice wake | hello | heard TEXT | say TEXT | stop | end   the wake word; the assistant's server speaks
//   battery <mV>        the fake cell's voltage
//   internet down|up    whether HTTP requests are answered (Wi-Fi stays connected)
//   media duration MS | loading MS | fail [TEXT]    the fake media player
//   card in|out         the microSD card
//   app alert | chrome hidden|shown    the shell services of sys/app.h
// Flags: --demo shows the toolkit demo instead of the system; --fresh boots as a
// new device (setup flow); --unbound makes the assistant ask for a binding code;
// --storage DIR keeps "/data" and "/sd" in DIR (DIR/data, DIR/sd) instead of a
// temp directory that is removed on exit, so a test can put files on the card,
// or installed apps in DIR/data/apps; --setting KEY=NUMBER stores a numeric
// setting before boot, as on a device restarted with it (not with --fresh).
// After each command it plays the time the command asked for ("OK <ms>") and then,
// unless settle is off, runs until nothing animates (bounded).
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

#include "demo/demo.h"
#include "gfx/png.h"
#include "hal/hal.h"
#include "platform/host/host.h"
#include "sys/boot.h"
#include "sys/console.h"
#include "sys/ui_loop.h"
#include "ui/animation.h"
#include "ui/view.h"
#include "wasm/package.h"
#include "world.h"

namespace {

constexpr uint32_t kFrameMs = 20;
// A spinner or other endless animation must not hang a script.
constexpr uint32_t kSettleLimitMs = 3000;
constexpr size_t kFrameBytes = hal::kScreenStride * hal::kScreenHeight;

// What the panel shows, as a PNG.
bool writePng(const std::string& path) {
    static uint8_t frame[kFrameBytes];
    hal::display::readBack(frame);
    return gfx::writePng(path.c_str(), {frame, hal::kScreenWidth, hal::kScreenHeight});
}

struct Recording {
    std::string dir;
    uint32_t leftMs = 0;
    int index = 0;
};
Recording gRecording;

void frame() {
    host::advance(kFrameMs);
    sys::runFrame();
    if (gRecording.leftMs == 0) return;
    char name[32];
    std::snprintf(name, sizeof name, "/frame_%04d.png", gRecording.index++);
    writePng(gRecording.dir + name);
    gRecording.leftMs -= std::min(gRecording.leftMs, kFrameMs);
}

void advance(uint32_t ms) {
    for (uint32_t t = 0; t < ms; t += kFrameMs) frame();
}

// A finger held down (touch down ... touch up) is not something to wait out.
void settle() {
    auto busy = [] { return ui::animator::active() || ui::screenInvalid(); };
    for (uint32_t t = 0; t < kSettleLimitMs && busy(); t += kFrameMs) frame();
}

// Collects a console reply so the runner can read the "OK <ms>" it must play.
class Reply : public sys::console::Writer {
public:
    void line(std::string_view text) override {
        if (lines_ == 0) first_ = text;
        ++lines_;
        std::cout << text << '\n';
    }
    uint32_t playMs() const {
        int ms = 0;
        if (first_.rfind("OK ", 0) != 0 || !sys::console::parseInt(first_.substr(3), ms)) return 0;
        return static_cast<uint32_t>(ms);
    }

private:
    std::string first_;
    int lines_ = 0;
};

bool parseSetting(std::string_view text, std::vector<std::pair<std::string, int64_t>>& out) {
    size_t equals = text.find('=');
    int value = 0;
    if (equals == std::string_view::npos || equals == 0 ||
        !sys::console::parseInt(text.substr(equals + 1), value)) {
        return false;
    }
    out.emplace_back(std::string(text.substr(0, equals)), value);
    return true;
}

}  // namespace

int main(int argc, char** argv) {
    bool demo = false;
    world::Options options;
    // The recorded replies live in the repository, two levels above build/host/sim.
    std::string self = argv[0];
    options.fixtures = self.substr(0, self.find_last_of('/') + 1) + "../../tests/fixtures";
    for (int i = 1; i < argc; ++i) {
        std::string_view flag = argv[i];
        if (flag == "--demo") {
            demo = true;
        } else if (flag == "--fresh") {
            options.fresh = true;
        } else if (flag == "--unbound") {
            options.unbound = true;
        } else if (flag == "--storage" && i + 1 < argc) {
            host::setStorageRoot(argv[++i]);
        } else if (flag == "--setting" && i + 1 < argc && parseSetting(argv[i + 1], options.settings)) {
            ++i;
        } else {
            std::fprintf(stderr, "usage: sim [--demo] [--fresh] [--unbound] [--storage DIR] [--setting KEY=NUMBER]...\n");
            return 2;
        }
    }

    hal::init();
    if (demo) {
        demo::install();
    } else {
        world::install(options);
        world::registerCommands();
        wasm::installApps();
        sys::boot();
        // Let the services finish starting: join Wi-Fi, fetch the weather.
        advance(3000);
    }
    sys::runFrame();

    bool settling = true;
    std::string line;
    while (std::getline(std::cin, line)) {
        size_t space = line.find(' ');
        std::string command = line.substr(0, space);
        std::string rest = space == std::string::npos ? "" : line.substr(space + 1);
        int ms = 0;

        if (command == "quit") {
            break;
        } else if (command == "advance") {
            if (sys::console::parseInt(rest, ms) && ms >= 0) {
                advance(static_cast<uint32_t>(ms));
                std::cout << "OK\n";
            } else {
                std::cout << "ERR usage: advance MS\n";
            }
        } else if (command == "shot" && !rest.empty()) {
            std::cout << (writePng(rest) ? "OK\n" : "ERR cannot write file\n");
        } else if (command == "record") {
            size_t split = rest.rfind(' ');
            if (split != std::string::npos && sys::console::parseInt(rest.substr(split + 1), ms) && ms >= 0) {
                gRecording = {rest.substr(0, split), static_cast<uint32_t>(ms), 0};
                std::cout << "OK\n";
            } else {
                std::cout << "ERR usage: record DIR MS\n";
            }
        } else if (command == "time") {
            if (sys::console::parseInt(rest, ms)) {
                host::setWallClock(ms);
                std::cout << "OK\n";
            } else {
                std::cout << "ERR usage: time EPOCH\n";
            }
        } else if (command == "settle") {
            settling = rest != "off";
            std::cout << "OK\n";
        } else {
            Reply reply;
            sys::console::feed(line.c_str(), reply);
            // A sample scheduled for the last instant is injected by a timer in one
            // frame and read by the loop in the next.
            advance(reply.playMs() + 2 * kFrameMs);
            if (settling) settle();
        }
        std::cout.flush();
    }
    return 0;
}
