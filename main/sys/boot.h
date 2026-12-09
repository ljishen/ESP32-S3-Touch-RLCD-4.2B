// System start, shared by the device's app_main and the simulator.
#pragma once

namespace sys {

// Starts the services in dependency order, creates the shell and makes it the
// root view, and registers the shell's console commands. Call once, on the UI
// thread, after hal::init(); then run the UI loop.
void boot();

}  // namespace sys
