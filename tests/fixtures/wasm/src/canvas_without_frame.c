/* Level 3: makes a canvas but has no rlcd_frame. */
#include "rlcd.h"

RLCD_EXPORT("rlcd_build") void rlcd_build(int screen) {
    (void)screen;
    rlcd_canvas(0);
}
RLCD_EXPORT("rlcd_event") void rlcd_event(int screen, int id, int value) { (void)screen, (void)id, (void)value; }
