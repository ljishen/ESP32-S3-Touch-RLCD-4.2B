// Decisions of the shell that are pure functions of their inputs.
#pragma once

#include <cstddef>
#include <cstdint>

namespace sys::shell {

// The live activity pill shows one activity and alternates when there are several.
inline constexpr uint32_t kPillRotateMs = 4000;
size_t pillIndex(size_t count, uint32_t nowMs);

struct LockInputs {
    int autoLockSeconds = 0;  // the setting; 0 = never
    uint32_t idleMs = 0;      // since the last touch or button
    bool touching = false;    // a finger is down (scrubbing, reading with a thumb on the glass)
    bool ringing = false;
    bool assistant = false;   // a conversation is on screen
    bool setup = false;
    bool standby = false;     // already there
};
bool shouldAutoLock(const LockInputs& in);

// Setting "appearance": 0 light, 1 dark, 2 automatic. Automatic follows the sun at
// the forecast place when there is a forecast, else it is dark from 19:00 to 07:00.
bool resolveDark(int appearance, bool hasForecast, bool daylight, int localHour);

}  // namespace sys::shell
