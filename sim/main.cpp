// Simulator runner: the debug console on stdin/stdout over the host platform, with
// virtual time. Besides the console protocol it understands:
//   advance <ms>        step virtual time in 20 ms frames
//   shot <file.png>     write what the panel shows as a PNG
//   record <dir> <ms>   write one PNG per frame for the next <ms> of virtual time
//   settle on|off       whether a command is followed by running until the UI rests
//   time <epoch>        set the wall clock (UTC seconds)
//   quit
//   voice hello | heard TEXT | say TEXT | stop | end    the assistant's server speaks
//   battery <mV>        the fake cell's voltage
//   internet down|up    whether HTTP requests are answered (Wi-Fi stays connected)
//   media duration MS | loading MS | fail [TEXT]    the fake media player
//   card in|out         the microSD card
//   app alert | fullscreen | dismiss | chrome hidden|shown    the shell services of sys/app.h
// Flags: --demo shows the toolkit demo instead of the system; --fresh boots as a
// new device (setup flow); --unbound makes the assistant ask for a binding code;
// --placeholders replaces every app by its placeholder (shell tests); --storage DIR
// keeps "/data" and "/sd" in DIR (DIR/data, DIR/sd) instead of a temp directory
// that is removed on exit, so a test can put files on the card.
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

#include "apps/registry.h"
#include "demo/demo.h"
#include "hal/hal.h"
#include "platform/host/host.h"
#include "sys/boot.h"
#include "sys/console.h"
#include "sys/ui_loop.h"
#include "ui/animation.h"
#include "ui/view.h"
#include "world.h"

namespace {

constexpr uint32_t kFrameMs = 20;
// A spinner or other endless animation must not hang a script.
constexpr uint32_t kSettleLimitMs = 3000;
constexpr size_t kFrameBytes = hal::kScreenStride * hal::kScreenHeight;

uint32_t crc32(const uint8_t* data, size_t length, uint32_t crc = 0) {
    crc = ~crc;
    for (size_t i = 0; i < length; ++i) {
        crc ^= data[i];
        for (int bit = 0; bit < 8; ++bit) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

void put32(std::vector<uint8_t>& out, uint32_t v) {
    for (int shift = 24; shift >= 0; shift -= 8) out.push_back(static_cast<uint8_t>(v >> shift));
}

void chunk(std::vector<uint8_t>& png, const char* kind, const std::vector<uint8_t>& data) {
    put32(png, static_cast<uint32_t>(data.size()));
    size_t start = png.size();
    png.insert(png.end(), kind, kind + 4);
    png.insert(png.end(), data.begin(), data.end());
    put32(png, crc32(png.data() + start, png.size() - start));
}

// 1-bit greyscale PNG of the presented frame. The image data is one stored
// (uncompressed) deflate block, which a frame of 15 kB fits in.
bool writePng(const std::string& path) {
    uint8_t frame[kFrameBytes];
    hal::display::readBack(frame);

    std::vector<uint8_t> raw;
    for (int y = 0; y < hal::kScreenHeight; ++y) {
        raw.push_back(0);  // filter: none
        for (int x = 0; x < hal::kScreenStride; ++x) {
            raw.push_back(static_cast<uint8_t>(~frame[y * hal::kScreenStride + x]));  // PNG: 1 = white
        }
    }
    uint32_t a = 1, b = 0;  // Adler-32
    for (uint8_t byte : raw) {
        a = (a + byte) % 65521;
        b = (b + a) % 65521;
    }
    auto length = static_cast<uint16_t>(raw.size());
    std::vector<uint8_t> zlib = {0x78, 0x01, 0x01,
                                 static_cast<uint8_t>(length), static_cast<uint8_t>(length >> 8),
                                 static_cast<uint8_t>(~length), static_cast<uint8_t>(~length >> 8)};
    zlib.insert(zlib.end(), raw.begin(), raw.end());
    put32(zlib, (b << 16) | a);

    std::vector<uint8_t> header;
    put32(header, hal::kScreenWidth);
    put32(header, hal::kScreenHeight);
    header.insert(header.end(), {1, 0, 0, 0, 0});  // 1 bit, greyscale

    std::vector<uint8_t> png = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
    chunk(png, "IHDR", header);
    chunk(png, "IDAT", zlib);
    chunk(png, "IEND", {});

    FILE* file = std::fopen(path.c_str(), "wb");
    if (file == nullptr) return false;
    bool ok = std::fwrite(png.data(), 1, png.size(), file) == png.size();
    return std::fclose(file) == 0 && ok;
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

}  // namespace

int main(int argc, char** argv) {
    bool demo = false, placeholders = false;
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
        } else if (flag == "--placeholders") {
            placeholders = true;
        } else if (flag == "--storage" && i + 1 < argc) {
            host::setStorageRoot(argv[++i]);
        } else {
            std::fprintf(stderr, "usage: sim [--demo] [--fresh] [--unbound] [--placeholders] [--storage DIR]\n");
            return 2;
        }
    }

    hal::init();
    if (demo) {
        demo::install();
    } else {
        world::install(options);
        world::registerCommands();
        app::usePlaceholders(placeholders);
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
