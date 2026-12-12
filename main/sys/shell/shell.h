// The shell: owns the scene (StandBy, Home, one app) and the system overlays.
// Created once by sys::boot(). The app-facing services are in sys/app.h.
#pragma once

#include "sys/console.h"

namespace ui {
class Screen;
}

namespace sys::shell {

// Builds the shell, makes it the root view and installs the touch filter and the
// button handler. Shows setup when it has not been done, else StandBy.
void create();

// For the console and tests.
void showStandBy();
void showHome();
void toggleControlCenter();
// Moves StandBy to a page (and the clock page to a face), as a swipe would.
void setStandByPage(int page, int face);
void describe(console::Fields& fields);
// The top screen of the app in the foreground, or null at Home, on StandBy and
// in setup.
ui::Screen* appScreen();
// Adds the shell's commands and `state` fields to the debug console (console_commands.cpp).
void registerConsole();

}  // namespace sys::shell
