// Simulator platform: virtual time, display, input, sensors, system and OTA.
#include "platform/host/host.h"

#include <csetjmp>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>

#include "hal/device.h"
#include "hal/hal.h"
#include "platform/host/internal.h"
#include "sys/runtime.h"

namespace {

constexpr size_t kFrameBytes = hal::kScreenStride * hal::kScreenHeight;

// A clock that was set at some instant of virtual time and has run since.
struct RunningClock {
    int64_t base = 0;
    uint64_t setAtMs = 0;
    bool valid = false;

    void set(int64_t utc) {
        base = utc;
        setAtMs = host::internal::uptimeMs();
        valid = true;
    }
    int64_t nowMs() const { return base * 1000 + static_cast<int64_t>(host::internal::uptimeMs() - setAtMs); }
    int64_t now() const { return nowMs() / 1000; }
};

struct State {
    uint64_t uptimeMs = 0;
    RunningClock wall;
    RunningClock rtc;
    bool holdWorkers = false;
    std::deque<std::function<void()>> heldWorkers;

    uint8_t frame[kFrameBytes] = {};
    std::deque<hal::touch::Sample> touches;
    std::deque<hal::buttons::Event> buttons;

    hal::climate::Reading climate{23.5f, 45.0f};
    bool climateOk = true;
    int batteryMillivolts = 3900;
    bool usbHost = false;

    uint32_t randomState = 0x2545F491u;
    bool rebootRequested = false;

    bool otaActive = false;
    bool otaFinished = false;
    bool otaActivated = false;
    bool otaConfirmed = false;
    size_t otaExpected = 0;
    size_t otaWritten = 0;
    std::string otaVersion;
};

State g;
std::jmp_buf* gRebootTrap = nullptr;

}  // namespace

namespace host {

uint64_t internal::uptimeMs() {
    return g.uptimeMs;
}

void reset() {
    g = State{};
    sys::reset();  // scheduled work does not survive a power cycle either
    internal::resetStorage();
    internal::resetNet();
    internal::resetAudio();
}

void advance(uint32_t ms) {
    g.uptimeMs += ms;
}

void setWallClock(int64_t utc) {
    g.wall.set(utc);
}

void holdWorkers(bool hold) {
    g.holdWorkers = hold;
}

size_t heldWorkers() {
    return g.heldWorkers.size();
}

void runHeldWorker() {
    if (g.heldWorkers.empty()) return;
    const std::function<void()> job = std::move(g.heldWorkers.front());
    g.heldWorkers.pop_front();
    job();
}

void setRtc(int64_t utc, bool valid) {
    g.rtc.set(utc);
    g.rtc.valid = valid;
}

void setClimate(float temperatureC, float humidityPercent, bool ok) {
    g.climate = {temperatureC, humidityPercent};
    g.climateOk = ok;
}

void setBatteryMillivolts(int millivolts) {
    g.batteryMillivolts = millivolts;
}

void setUsbHost(bool connected) {
    g.usbHost = connected;
}

size_t otaBytesWritten() {
    return g.otaWritten;
}

bool otaFinished() {
    return g.otaFinished;
}

bool otaActivated() {
    return g.otaActivated;
}

bool otaConfirmed() {
    return g.otaConfirmed;
}

void setOtaImageVersion(const std::string& version) {
    g.otaVersion = version;
}

bool rebootRequested() {
    return g.rebootRequested;
}

bool catchReboot(const std::function<void()>& body) {
    std::jmp_buf trap;
    std::jmp_buf* outer = gRebootTrap;
    gRebootTrap = &trap;
    // volatile: read after longjmp, so it must not live in a register.
    volatile bool rebooted = true;
    if (setjmp(trap) == 0) {
        body();
        rebooted = false;
    }
    gRebootTrap = outer;
    return rebooted;
}

}  // namespace host

namespace hal {

void init() {}

uint32_t millis() {
    return static_cast<uint32_t>(g.uptimeMs);
}

void waitForUi(uint32_t) {}

void wakeUi() {}

void sleep(uint32_t ms) { host::advance(ms); }

void worker(std::function<void()> fn, bool first) {
    if (g.holdWorkers && first) {
        g.heldWorkers.push_front(std::move(fn));
    } else if (g.holdWorkers) {
        g.heldWorkers.push_back(std::move(fn));
    } else {
        fn();
    }
}

void compute(std::function<void()> fn) { worker(std::move(fn)); }

namespace display {

void setMode(Mode) {}

void present(const uint8_t* pixels, bool inverted) {
    for (size_t i = 0; i < kFrameBytes; ++i) {
        g.frame[i] = inverted ? static_cast<uint8_t>(~pixels[i]) : pixels[i];
    }
}

void readBack(uint8_t* pixels) {
    std::memcpy(pixels, g.frame, kFrameBytes);
}

}  // namespace display

namespace touch {

bool read(Sample& out) {
    if (g.touches.empty()) return false;
    out = g.touches.front();
    g.touches.pop_front();
    return true;
}

void inject(const Sample& sample) {
    g.touches.push_back(sample);
}

}  // namespace touch

namespace buttons {

bool poll(Event& out) {
    if (g.buttons.empty()) return false;
    out = g.buttons.front();
    g.buttons.pop_front();
    return true;
}

void inject(const Event& event) {
    g.buttons.push_back(event);
}

}  // namespace buttons

namespace clock {

int64_t now() {
    return g.wall.valid ? g.wall.now() : 0;
}

int64_t nowMs() {
    return g.wall.valid ? g.wall.nowMs() : 0;
}

void set(int64_t utc) {
    g.wall.set(utc);
}

}  // namespace clock

namespace rtc {

bool read(int64_t& utc) {
    if (!g.rtc.valid) return false;
    utc = g.rtc.now();
    return true;
}

bool write(int64_t utc) {
    g.rtc.set(utc);
    return true;
}

}  // namespace rtc

namespace climate {

bool read(Reading& out) {
    if (!g.climateOk) return false;
    out = g.climate;
    return true;
}

}  // namespace climate

namespace battery {

bool readMillivolts(int& out) {
    if (g.batteryMillivolts <= 0) return false;
    out = g.batteryMillivolts;
    return true;
}

bool usbHost() { return g.usbHost; }

}  // namespace battery

namespace sys {

Heap heap() {
    return {200 * 1024};
}

void* allocDma(size_t bytes) { return std::malloc(bytes); }

void* allocLarge(size_t bytes) {
    return std::malloc(bytes);
}

void reboot() {
    g.rebootRequested = true;
    if (gRebootTrap != nullptr) std::longjmp(*gRebootTrap, 1);
    // Nobody is waiting for the reboot, and this function may not return.
    std::fprintf(stderr, "host: reboot requested\n");
    std::exit(host::kRebootExitCode);
}

const char* version() {
    return "v1.0.0";
}

const char* buildDate() {
    return "2026-01-01";
}

const char* model() {
    return "ESP32-S3-Touch-RLCD-4.2B";
}

std::string deviceId() {
    return "02:00:00:00:00:01";
}

// xorshift32: the same sequence after every host::reset(), so tests repeat.
void random(void* buffer, size_t length) {
    auto* bytes = static_cast<uint8_t*>(buffer);
    for (size_t i = 0; i < length; ++i) {
        g.randomState ^= g.randomState << 13;
        g.randomState ^= g.randomState >> 17;
        g.randomState ^= g.randomState << 5;
        bytes[i] = static_cast<uint8_t>(g.randomState >> 24);
    }
}

void holdAwake(bool) {}

}  // namespace sys

namespace ota {

bool begin(size_t imageSize) {
    g.otaActive = true;
    g.otaFinished = false;
    g.otaActivated = false;
    g.otaExpected = imageSize;
    g.otaWritten = 0;
    return true;
}

bool write(const void*, size_t length) {
    if (!g.otaActive) return false;
    g.otaWritten += length;
    return true;
}

bool finish(std::string& versionOut) {
    if (!g.otaActive) return false;
    g.otaActive = false;
    if (g.otaWritten == 0 || (g.otaExpected != 0 && g.otaWritten != g.otaExpected)) return false;
    g.otaFinished = true;
    versionOut = g.otaVersion.empty() ? sys::version() : g.otaVersion;
    return true;
}

bool activate() {
    if (!g.otaFinished) return false;
    g.otaActivated = true;
    return true;
}

void abort() {
    g.otaActive = false;
    g.otaFinished = false;
}

void confirmRunning() {
    g.otaConfirmed = true;
}

}  // namespace ota

}  // namespace hal
