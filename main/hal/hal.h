// The only interface between portable code and a platform (esp32 or host).
// Portable code includes this header and nothing platform-specific.
#pragma once

#include <cstdint>
#include <functional>

namespace hal {

inline constexpr int kScreenWidth = 400;
inline constexpr int kScreenHeight = 300;
inline constexpr int kScreenStride = kScreenWidth / 8;

// Brings up the platform. Called once before anything else.
void init();

// Monotonic milliseconds since boot. On the host this is a virtual clock.
uint32_t millis();
// Blocks the UI thread until wakeUi() is called, input is pending, or the timeout
// passes. This is where the device sleeps. Returns immediately on the host.
void waitForUi(uint32_t timeoutMs);
// Thread-safe: makes a pending or future waitForUi() return.
void wakeUi();
// Runs fn on a background worker thread (inline on the host). `first`: ahead of
// the jobs waiting for a worker, though still after those running.
void worker(std::function<void()> fn, bool first = false);
// Runs fn on a thread of its own for work that only computes in memory
// (compiling an installed app), so it never waits behind the workers. Its stack
// is in PSRAM: fn must not touch the flash (no /data, settings or update).
// Jobs run one at a time, in order; posting never blocks. If the task cannot be
// created, jobs go to hal::worker instead. Inline on the host, or held with the workers.
void compute(std::function<void()> fn);
// Blocks the calling worker for ms. On the host it moves the virtual clock instead.
void sleep(uint32_t ms);

namespace display {
// Refresh behaviour of the panel. Active while animating or touched; Idle otherwise.
enum class Mode : uint8_t { Active, Idle };
void setMode(Mode mode);
// Shows a frame: 400x300, row-major, kScreenStride bytes per row, MSB = leftmost,
// bit 1 = ink. `inverted` swaps ink and paper (dark appearance). Only the columns
// that differ from the previous frame are sent. May return while they are on
// their way: the caller's buffer is copied first, and the next call waits.
void present(const uint8_t* pixels, bool inverted);
// Copies the frame last presented, as it appears (inversion applied), same format.
void readBack(uint8_t* pixels);
}  // namespace display

namespace touch {
struct Sample {
    bool down;
    int16_t x;
    int16_t y;
    uint32_t timeMs;
};
// Reads the current state of the touch panel (first contact only).
// Returns false if nothing new is available since the last call.
bool read(Sample& out);
// Test hook: feeds a synthetic sample through the same path as the panel.
void inject(const Sample& sample);
}  // namespace touch

namespace buttons {
enum class Button : uint8_t { Home, Side };  // BOOT, KEY
enum class Action : uint8_t { Press, LongPress };
struct Event {
    Button button;
    Action action;
};
// Pops the next button event. Returns false if the queue is empty.
bool poll(Event& out);
void inject(const Event& event);
}  // namespace buttons

}  // namespace hal
