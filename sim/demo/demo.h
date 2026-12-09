// A small scene that exercises the UI toolkit in the simulator until the real
// shell exists: a navigation stack with a scrolling list, a detail screen with a
// large title, a pager and a sheet. Used by tests/ui/test_toolkit.py.
#pragma once

namespace demo {

// Builds the scene, makes it the UI root, installs the left-edge back gesture and
// adds its fields (nav depth, scroll offset, ...) to the console's `state`.
void install();

}  // namespace demo
