#include <string>
#include <thread>
#include <vector>

#include "hal/hal.h"
#include "platform/host/host.h"
#include "sim_run.h"
#include "sys/runtime.h"
#include "test.h"

TEST(runtime_posts_run_in_order_on_the_next_turn) {
    host::reset();
    std::string log;
    sys::post([&] { log += 'a'; });
    sys::post([&] {
        log += 'b';
        sys::post([&] { log += 'd'; });  // waits for the following turn
    });
    sys::post([&] { log += 'c'; });
    CHECK_EQ(log, std::string());
    CHECK_EQ(sys::nextTimerDelayMs(), 0u);
    sys::runPending();
    CHECK_EQ(log, std::string("abc"));
    sys::runPending();
    CHECK_EQ(log, std::string("abcd"));
    CHECK_EQ(sys::nextTimerDelayMs(), UINT32_MAX);
}

TEST(runtime_post_is_thread_safe) {
    host::reset();
    int count = 0;
    std::vector<std::thread> threads;
    for (int t = 0; t < 4; ++t) {
        threads.emplace_back([&] {
            for (int i = 0; i < 500; ++i) sys::post([&] { ++count; });
        });
    }
    for (auto& thread : threads) thread.join();
    sys::runPending();
    CHECK_EQ(count, 2000);
}

TEST(runtime_timers_fire_when_due) {
    host::reset();
    std::string log;
    sys::after(300, [&] { log += 'b'; });
    sys::after(100, [&] { log += 'a'; });
    sys::every(250, [&] { log += '.'; });
    CHECK_EQ(sys::nextTimerDelayMs(), 100u);
    sys::runPending();
    CHECK_EQ(log, std::string());
    host::advance(99);
    sys::runPending();
    CHECK_EQ(log, std::string());
    CHECK_EQ(sys::nextTimerDelayMs(), 1u);
    runFor(1);
    CHECK_EQ(log, std::string("a"));
    runFor(900);
    CHECK_EQ(log, std::string("a.b..."));
    // Several due at once fire in deadline order, each only once.
    log.clear();
    sys::after(20, [&] { log += '2'; });
    sys::after(10, [&] { log += '1'; });
    host::advance(600);
    sys::runPending();
    CHECK_EQ(log, std::string("12."));
    sys::runPending();
    CHECK_EQ(log, std::string("12."));
}

TEST(runtime_cancel_and_reentrancy) {
    host::reset();
    std::string log;
    sys::TimerId victim = sys::after(100, [&] { log += 'x'; });
    sys::after(100, [&] { log += 'y'; });
    sys::after(50, [&] {
        log += 'c';
        sys::cancel(victim);
        sys::after(0, [&] { log += 'n'; });  // started while firing: next turn
    });
    host::advance(100);
    sys::runPending();
    CHECK_EQ(log, std::string("cy"));
    sys::runPending();
    CHECK_EQ(log, std::string("cyn"));

    // A repeating timer may cancel itself, and with it the closure that is running.
    int ticks = 0;
    sys::TimerId self = 0;
    auto guard = std::make_shared<int>(7);
    self = sys::every(10, [&, guard] {
        if (++ticks == 3) {
            sys::cancel(self);
            sys::after(5, [&] { ticks += 100; });
        }
        CHECK_EQ(*guard, 7);
    });
    guard.reset();
    runFor(200);
    CHECK_EQ(ticks, 103);
    sys::cancel(self);
    sys::cancel(9999999);
    CHECK_EQ(sys::nextTimerDelayMs(), UINT32_MAX);
}

TEST(runtime_timers_survive_millis_wrap) {
    host::reset();
    host::advance(UINT32_MAX - 499);  // 500 ms before the 32-bit counter wraps
    CHECK_EQ(hal::millis(), UINT32_MAX - 499);
    int once = 0, ticks = 0;
    sys::after(1000, [&] { ++once; });
    sys::every(400, [&] { ++ticks; });
    sys::runPending();
    CHECK_EQ(once, 0);
    CHECK_EQ(sys::nextTimerDelayMs(), 400u);
    runFor(999);
    CHECK_EQ(once, 0);
    CHECK_EQ(ticks, 2);
    CHECK(hal::millis() < 1000u);
    runFor(1);
    CHECK_EQ(once, 1);
    runFor(1000);
    CHECK_EQ(ticks, 5);
}

TEST(runtime_async_runs_work_then_done) {
    host::reset();
    std::string log;
    sys::async([&] { log += 'w'; }, [&] { log += 'd'; });
    log += '.';
    CHECK_EQ(log, std::string("wd."));  // the simulator has no workers: both ran inline
    sys::async([&] { log += 'x'; });
    CHECK_EQ(log, std::string("wd.x"));
    // From a timer, like the services do.
    sys::after(10, [&] { sys::async([&] { log += '1'; }, [&] { log += '2'; }); });
    sys::after(10, [&] { sys::post([&] { log += '3'; }); });  // posted by a timer: same turn
    host::advance(10);
    sys::runPending();
    CHECK_EQ(log, std::string("wd.x123"));
}

TEST(runtime_async_first_goes_ahead_of_the_waiting_work) {
    host::reset();
    std::string log;
    host::holdWorkers(true);
    sys::async([&] { log += 'a'; });
    sys::async([&] { log += 'b'; });
    sys::asyncFirst([&] { log += 'F'; }, [&] { log += 'D'; });
    while (host::heldWorkers() > 0) host::runHeldWorker();
    host::holdWorkers(false);
    sys::runPending();
    CHECK_EQ(log, std::string("FabD"));
}

TEST(runtime_transfers_run_one_after_the_other) {
    host::reset();
    std::string log;
    // One started by another waits for it to end, and both report.
    sys::transfer([&] {
        sys::transfer([&] { log += 'b'; }, [&] { log += 'B'; });
        log += 'a';
    }, [&] { log += 'A'; });
    sys::runPending();
    CHECK_EQ(log, std::string("aAbB"));
    // A reset while one waits for a worker leaves the lane open.
    host::holdWorkers(true);
    sys::transfer([&] { log += 'x'; });
    host::reset();
    sys::transfer([&] { log += 'c'; });
    CHECK_EQ(log, std::string("aAbBc"));
}

TEST(runtime_reset_drops_scheduled_work) {
    host::reset();
    int fired = 0;
    sys::post([&] { ++fired; });
    sys::after(10, [&] { ++fired; });
    sys::every(10, [&] { ++fired; });
    host::reset();
    host::advance(100);
    sys::runPending();
    CHECK_EQ(fired, 0);
}
