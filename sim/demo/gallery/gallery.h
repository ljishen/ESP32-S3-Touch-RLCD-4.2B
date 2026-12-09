// A gallery of the toolkit's controls for the simulator: one screen per control
// family, used by tests/ui/test_controls.py and for looking at the controls.
#pragma once

#include <memory>

#include "ui/screen.h"

// The gallery's root screen: a list with one row per family. Push it on a NavStack.
std::unique_ptr<ui::Screen> makeControlsGallery();

namespace gallery {

// Adds the console command `gallery [page]`, which replaces the UI root with the
// gallery (and optionally opens a page: buttons, toggles, list, pickers, text,
// tabs, modals, empty, charts), and the gallery's fields in `state`.
void install();

}  // namespace gallery
