// Shared by the service tests: virtual time that fires timers when they are due.
#pragma once

#include <algorithm>
#include <cstdint>

#include "platform/host/host.h"
#include "sys/runtime.h"

inline void runFor(uint32_t ms) {
    sys::runPending();
    while (ms > 0) {
        const uint32_t step = std::max<uint32_t>(1, std::min(ms, sys::nextTimerDelayMs()));
        host::advance(step);
        ms -= step;
        sys::runPending();
    }
}
