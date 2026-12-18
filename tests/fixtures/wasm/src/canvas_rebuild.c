/* Level 3. Every screen is a canvas whose each frame asks for rlcd_reload and
 * draws row 1 from x 0 as long as how many frames there were, and each
 * rlcd_build saves how many builds there were. Building screen 1 also
 * takes SPINS turns of a loop: more instructions than a frame may use, fewer
 * than another call may. */
#include "rlcd.h"

/* About 3.75 instructions a turn (measured): about 172000, between the two. */
#define SPINS 46000

static int builds, frames;
static volatile int spins;

RLCD_EXPORT("rlcd_build") void rlcd_build(int screen) {
    rlcd_canvas(0);
    ++builds;
    rlcd_save(&builds, sizeof builds);
    if (screen == 1)
        for (int i = 0; i < SPINS; ++i) ++spins;
}
RLCD_EXPORT("rlcd_event") void rlcd_event(int screen, int id, int value) { (void)screen, (void)id, (void)value; }
RLCD_EXPORT("rlcd_frame") void rlcd_frame(int screen, int ms) {
    (void)screen, (void)ms;
    rlcd_line(0, 0, 399, 0, RLCD_INK);
    rlcd_fill(0, 1, ++frames, 1, RLCD_INK);
    rlcd_reload();
}
