// The screens of a running installed app: each is a ui::ListScreen that shows
// what the app described for it (runtime.h), and every screen of one launch
// shares the same running module. UI thread only.
#pragma once

#include <cstddef>
#include <memory>

#include "ui/nav_stack.h"
#include "ui/screen.h"

namespace wasm {

struct Package;

inline constexpr size_t kMaxDepth = 8;  // screens on the app's stack

// Returns the package's root screen (screen 0), which shows only the app's name
// while hal::compute's task compiles the module, with a "Loading…" row once that
// takes longer than kLoadingRowDelayMs (screen.cpp); then it shows what the app describes. If the module
// cannot be loaded, or the app stops later, the shell quits the app and a
// banner says so.
std::unique_ptr<ui::Screen> makeRoot(std::shared_ptr<const Package> package);
// AppInfo::openRoute of an installed app: pushes the screen its manifest's
// "routes" names over the root. Only for the newest launch, whose stack it is.
void openRoute(ui::NavStack& nav, const char* route);

// The debug console's `state` field wasmError: why the last installed app
// stopped, "" while none has.
void registerConsole();

}  // namespace wasm
