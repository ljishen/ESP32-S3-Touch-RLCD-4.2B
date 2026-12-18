// UI-thread scheduling: posted closures, timers and background work.
#pragma once

#include <cstdint>
#include <functional>

namespace sys {

using TimerId = uint32_t;

// Thread-safe: runs fn on the UI thread on its next turn.
void post(std::function<void()> fn);

// UI thread only. Timers fire on the UI thread; `every` repeats until cancelled.
TimerId after(uint32_t delayMs, std::function<void()> fn);
TimerId every(uint32_t periodMs, std::function<void()> fn);
void cancel(TimerId id);

// Runs `work` on a worker thread, then `done` on the UI thread.
// On the simulator both run inline, in order.
void async(std::function<void()> work, std::function<void()> done = {});
// As async, ahead of the work waiting for a worker: for what the user waits on.
void asyncFirst(std::function<void()> work, std::function<void()> done = {});
// As async, for work that is an HTTP transfer. hal::http does one at a time, so
// these run one after the other: one that waits for another, for minutes behind a
// firmware download, does not hold the second worker meanwhile.
void transfer(std::function<void()> work, std::function<void()> done = {});
// As async, with `work` on hal::compute's thread: memory-only work, no flash.
void compute(std::function<void()> work, std::function<void()> done = {});

// For the UI loop: runs everything that is due, and reports how long until the
// next timer (UINT32_MAX when there is none).
void runPending();
uint32_t nextTimerDelayMs();

// Drops every posted closure, transfer and timer, as a power cycle would. The simulator
// calls this from host::reset() so one test's timers do not fire in the next.
void reset();

}  // namespace sys
