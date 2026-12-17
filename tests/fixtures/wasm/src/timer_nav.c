/* A timer that navigates. Arm: sets a 1 s timer and pushes screen 1. Again
 * (on screen 1): sets the timer once more. The timer pushes screen 1. */
#include "rlcd.h"

RLCD_EXPORT("rlcd_build") void rlcd_build(int screen) {
    rlcd_title(screen == 0 ? "timer" : "pushed");
    if (screen == 0) rlcd_row(1, "Arm", "", RLCD_CHEVRON);
    if (screen == 1) rlcd_row(2, "Again", "", RLCD_NONE);
}
RLCD_EXPORT("rlcd_event") void rlcd_event(int screen, int id, int value) {
    (void)screen, (void)value;
    rlcd_set_timer(1000);
    if (id == 1) rlcd_push(1);
}
RLCD_EXPORT("rlcd_timer") void rlcd_timer(void) { rlcd_push(1); }
