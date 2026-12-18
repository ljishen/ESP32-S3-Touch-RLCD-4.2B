#include "sys/runtime.h"

#include <algorithm>
#include <deque>
#include <memory>
#include <mutex>
#include <utility>
#include <vector>

#include "hal/hal.h"

namespace sys {

namespace {

struct Timer {
    TimerId id;
    uint32_t dueMs;
    uint32_t periodMs;  // 0 = fires once
    // Shared so a timer that cancels itself does not destroy the closure it is running.
    std::shared_ptr<std::function<void()>> fn;
};

std::mutex gPostMutex;
std::vector<std::function<void()>> gPosted;

std::mutex gTransferMutex;
std::deque<std::function<void()>> gTransfers;  // waiting for the one that runs
bool gTransferring = false;

// UI thread only.
std::vector<Timer> gTimers;
TimerId gNextId = 1;

// Non-zero while this thread is inside async(): tells the work closure that the
// platform is running it inline rather than on a worker.
thread_local int tAsyncDepth = 0;

// How long ago `dueMs` passed, negative if it is still ahead. The subtraction wraps
// with hal::millis(), so this holds across the 49-day rollover for any delay below
// 2^31 ms.
int32_t overdueMs(const Timer& timer, uint32_t nowMs) {
    return static_cast<int32_t>(nowMs - timer.dueMs);
}

TimerId addTimer(uint32_t delayMs, uint32_t periodMs, std::function<void()> fn) {
    const TimerId id = gNextId++;
    gTimers.push_back({id, hal::millis() + delayMs, periodMs,
                       std::make_shared<std::function<void()>>(std::move(fn))});
    return id;
}

void runPosted() {
    std::vector<std::function<void()>> batch;
    {
        std::lock_guard lock(gPostMutex);
        batch.swap(gPosted);
    }
    for (auto& fn : batch) fn();
}

void runTimers() {
    const uint32_t nowMs = hal::millis();
    // Decide what fires before running anything: timers started by a callback,
    // even with no delay, wait for the next turn, so this always terminates.
    std::vector<std::pair<int32_t, TimerId>> due;
    for (const Timer& timer : gTimers) {
        if (overdueMs(timer, nowMs) >= 0) due.emplace_back(overdueMs(timer, nowMs), timer.id);
    }
    std::sort(due.begin(), due.end(), [](const auto& a, const auto& b) {
        return a.first != b.first ? a.first > b.first : a.second < b.second;
    });

    for (const auto& entry : due) {
        // Look it up again: an earlier callback may have cancelled it or reset everything.
        const auto it = std::find_if(gTimers.begin(), gTimers.end(),
                                     [&](const Timer& timer) { return timer.id == entry.second; });
        if (it == gTimers.end()) continue;
        const auto fn = it->fn;
        if (it->periodMs == 0) {
            gTimers.erase(it);
        } else {
            // From now, not from the missed deadline: after a long sleep a repeating
            // timer fires once, not once per period it slept through.
            it->dueMs = nowMs + it->periodMs;
        }
        (*fn)();
    }
}

}  // namespace

void post(std::function<void()> fn) {
    {
        std::lock_guard lock(gPostMutex);
        gPosted.push_back(std::move(fn));
    }
    hal::wakeUi();
}

TimerId after(uint32_t delayMs, std::function<void()> fn) {
    return addTimer(delayMs, 0, std::move(fn));
}

TimerId every(uint32_t periodMs, std::function<void()> fn) {
    return addTimer(periodMs, std::max<uint32_t>(periodMs, 1), std::move(fn));
}

void cancel(TimerId id) {
    std::erase_if(gTimers, [id](const Timer& timer) { return timer.id == id; });
}

namespace {

void runAsync(void (*run)(std::function<void()>), std::function<void()> work, std::function<void()> done) {
    ++tAsyncDepth;
    run([work = std::move(work), done = std::move(done)]() mutable {
        work();
        if (!done) return;
        if (tAsyncDepth > 0) {
            done();  // still inside async() on the calling thread: the platform has no workers
        } else {
            post(std::move(done));
        }
    });
    --tAsyncDepth;
}

void runTransfers() {
    for (;;) {
        std::function<void()> job;
        {
            std::lock_guard lock(gTransferMutex);
            gTransferring = !gTransfers.empty();
            if (!gTransferring) return;
            job = std::move(gTransfers.front());
            gTransfers.pop_front();
        }
        job();
    }
}

void queueTransfer(std::function<void()> job) {
    {
        std::lock_guard lock(gTransferMutex);
        gTransfers.push_back(std::move(job));
        if (std::exchange(gTransferring, true)) return;
    }
    hal::worker(runTransfers);
}

}  // namespace

void async(std::function<void()> work, std::function<void()> done) {
    runAsync([](std::function<void()> job) { hal::worker(std::move(job)); }, std::move(work), std::move(done));
}

void asyncFirst(std::function<void()> work, std::function<void()> done) {
    runAsync([](std::function<void()> job) { hal::worker(std::move(job), true); }, std::move(work), std::move(done));
}

void transfer(std::function<void()> work, std::function<void()> done) {
    runAsync(queueTransfer, std::move(work), std::move(done));
}

void compute(std::function<void()> work, std::function<void()> done) {
    runAsync(hal::compute, std::move(work), std::move(done));
}

void runPending() {
    // Timers first, so what they post (the `done` of background work, typically)
    // runs in the same turn. A closure posted by a closure waits for the next
    // turn, or one that reposts itself would spin here.
    runTimers();
    runPosted();
}

uint32_t nextTimerDelayMs() {
    {
        std::lock_guard lock(gPostMutex);
        if (!gPosted.empty()) return 0;
    }
    const uint32_t nowMs = hal::millis();
    uint32_t delay = UINT32_MAX;
    for (const Timer& timer : gTimers) {
        const int32_t overdue = overdueMs(timer, nowMs);
        delay = std::min(delay, overdue >= 0 ? 0 : static_cast<uint32_t>(-overdue));
    }
    return delay;
}

void reset() {
    {
        std::lock_guard lock(gPostMutex);
        gPosted.clear();
    }
    {
        std::lock_guard lock(gTransferMutex);
        gTransfers.clear();
        gTransferring = false;  // the host may have dropped the worker's job with the rest
    }
    gTimers.clear();
}

}  // namespace sys
