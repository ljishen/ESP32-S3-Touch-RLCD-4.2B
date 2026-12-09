// Now Playing: the sheet raised from the mini player, with the scrubber, the
// transport and the volume. Everything it shows comes from svc/audio.h.
#pragma once

#include "sys/console.h"

namespace app::music {

// Raises the sheet over the app; does nothing while it is already up.
void presentNowPlaying();
// For the console's `state`: whether the sheet is up and what its readouts say.
void describeNowPlaying(sys::console::Fields& f);

}  // namespace app::music
