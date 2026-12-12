// Shared by the service tests: virtual time that fires timers when they are due,
// and a look at what a request sent.
#pragma once

#include <algorithm>
#include <cstdint>
#include <string>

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

// The value of a request header, "" if it was not sent.
inline std::string header(const hal::http::Headers& headers, const char* name) {
    for (const auto& [key, value] : headers) {
        if (key == name) return value;
    }
    return "";
}
