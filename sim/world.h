// The simulator's stand-in for the world outside the device: a fixed date, a
// battery, a room, Wi-Fi networks, the weather service and the assistant service.
#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace world {

struct Options {
    bool fresh = false;    // first boot: setup not done, no network known
    bool unbound = false;  // the assistant service answers with a binding code
    std::string fixtures;  // directory holding the recorded HTTP replies
    // Numeric settings stored before boot, as a device restarted with them would have.
    std::vector<std::pair<std::string, int64_t>> settings;
};

// Call after hal::init() and before sys::boot().
void install(const Options& options);

// Console command `voice hello | heard TEXT | say TEXT | stop | end`: plays the
// assistant service's side of a conversation.
// Console command `release VERSION`: publishes a firmware release for the update
// service to find, download and install.
void registerCommands();

}  // namespace world
