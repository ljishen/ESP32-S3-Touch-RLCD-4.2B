// Decisions of the shell that are pure functions of their inputs.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "sys/shell/home_layout.h"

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

// An app as the assistant's screen tool names it: "日历, Calendar", or one name when
// the two are the same (an installed app with no Simplified Chinese name).
std::string assistantAppName(std::string_view zh, std::string_view en);

// Installed apps the assistant's screen tool lists by name: each adds to its
// description and to the enum of ids, and the size the service accepts for
// tools/list is unknown. Built-in apps are always listed.
inline constexpr size_t kMaxAssistantInstalled = 16;
// And of their routes (from manifest.json, up to core::kMaxAppRoutes each), the first this many
// in the same order: each adds a page name to the tool's description and enum.
inline constexpr size_t kMaxAssistantInstalledRoutes = 16;
// Of the installed apps `ids`, those the tool lists: the first
// kMaxAssistantInstalled in Home's order (page by page), so the ones the user
// keeps up front; an app not on Home (not yet placed) after them.
std::vector<std::string> installedForAssistant(const HomeLayout& home, std::vector<std::string> ids);

}  // namespace sys::shell
