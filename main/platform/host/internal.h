// Shared between the host platform's source files: the virtual clock and the
// per-area reset hooks that host::reset() calls.
#pragma once

#include <cstdint>

namespace host::internal {

// Virtual milliseconds since power-on, without the 32-bit wrap of hal::millis(),
// so deadlines kept by the fakes stay ordered across a wrap.
uint64_t uptimeMs();

bool wifiConnected();

void resetStorage();
void resetNet();
void resetAudio();

}  // namespace host::internal
