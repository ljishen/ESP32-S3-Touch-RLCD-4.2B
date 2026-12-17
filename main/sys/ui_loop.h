// The UI loop: input, timers, animation, drawing, presenting. One thread.
#pragma once

#include <cstdint>
#include <functional>

#include "gfx/canvas.h"
#include "hal/hal.h"
#include "ui/view.h"

namespace sys {

// The beat frames are drawn on: about one frame per refresh of the panel in its
// Active mode (32 Hz, display.cpp), a little faster so that it rarely shows the
// same frame twice (nothing syncs the two): frames drawn at 50 Hz were partly
// never seen, and motion stepped by 20 or 40 ms in turn.
inline constexpr uint32_t kFrameMs = 31;

// The view tree that is drawn and receives touches. Not owned. Null shows nothing.
void setRoot(ui::View* root);

// One iteration: read touch and buttons, run posted closures and due timers, step
// animations, tick the visible tree, and if anything is invalid draw the scene and
// present it. Returns true if a frame was presented. With nothing invalid it
// neither draws nor presents.
bool runFrame();

// The device's main loop; never returns. 32 Hz while animating or touched,
// otherwise sleeps until the next timer, input or hal::wakeUi().
[[noreturn]] void run();

// True while frames are needed without further input: an animation is running, a
// finger is down, or something is invalid.
bool uiActive();

// For what moves by itself on a timer (a game's frames): this frame keeps the
// panel in its Active mode, as input does. Otherwise the panel goes to Idle
// once input has stopped, and shows such motion about once a second.
void keepActive();

// Dark appearance: the same frame presented inverted.
void setDarkMode(bool dark);
bool darkMode();

// Hooks for the shell.
// Every button event goes here.
void setButtonHandler(std::function<void(const hal::buttons::Event&)> handler);
// Sees each touch sample before the views; return true to consume it (edge
// gestures). See ui::TouchDispatcher::preFilter.
void setTouchFilter(std::function<bool(const hal::touch::Sample&)> filter);
// Sends Cancel to the view tracking the current touch; the rest of the contact
// still passes through the filter but not to the views.
void cancelTouch();
bool touching();

// The 400 x 300 canvas the scene is drawn into (for screenshots and app-open zooms).
gfx::Canvas& screenCanvas();

struct FrameStats {
    uint32_t frames = 0;         // presented since the last reset
    uint32_t drawUs = 0;         // last frame: layout + draw
    uint32_t presentUs = 0;      // last frame: hal::display::present
    uint32_t maxDrawUs = 0;
    uint32_t maxPresentUs = 0;
    uint32_t worstFrameUs = 0;   // largest draw + present
    uint64_t totalDrawUs = 0;
    uint64_t totalPresentUs = 0;
};
const FrameStats& frameStats();
void resetFrameStats();

}  // namespace sys
