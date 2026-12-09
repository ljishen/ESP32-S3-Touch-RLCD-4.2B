// Banners and live activities posted by services and shown by the shell, and the
// Do Not Disturb decision that sound-producing services consult. Thread-safe.
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace svc::notify {

struct Banner {
    std::string icon;  // icon name from assets/icons.txt
    std::string title;
    std::string message;
    uint32_t durationMs = 4000;
    bool critical = false;  // shown even while Do Not Disturb is active
};

// At most one live activity of each kind.
enum class Activity : uint8_t { Timer, Music, Assistant, Recording };

struct LiveActivity {
    Activity kind;
    std::string icon;
    std::string text;
};

struct Snapshot {
    std::vector<LiveActivity> activities;  // most recently started first
    size_t pendingBanners = 0;
};

void begin();

// Queues a banner. Only the newest few are kept if nobody shows them.
void post(Banner banner);
// For the shell: takes the oldest queued banner. Returns false if there is none.
bool popBanner(Banner& out);

// Starts a live activity or replaces the one of the same kind. With an updater,
// snapshot() calls it (on the caller's thread, outside any notify lock) to get the
// current text, so a countdown stays fresh without reposting every second.
void setActivity(Activity kind, std::string icon, std::string text,
                 std::function<std::string()> updater = {});
void clearActivity(Activity kind);

Snapshot snapshot();
uint32_t version();

// True while Do Not Disturb applies: switched on, or scheduled and inside the
// window. Sounds that are not alarms stay silent then.
bool quietNow();

}  // namespace svc::notify
