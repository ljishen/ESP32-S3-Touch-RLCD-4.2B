/* Pushes a screen when its root comes on display. */
#include "rlcd.h"

RLCD_EXPORT("rlcd_build") void rlcd_build(int screen) { (void)screen; }
RLCD_EXPORT("rlcd_event") void rlcd_event(int screen, int id, int value) { (void)screen, (void)id, (void)value; }
RLCD_EXPORT("rlcd_visible") void rlcd_visible(int screen, int shown) {
    (void)screen;
    if (shown) rlcd_push(1);
}
