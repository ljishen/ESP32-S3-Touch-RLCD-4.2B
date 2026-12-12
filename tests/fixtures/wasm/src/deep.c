/* Pushes one more screen on every tap. */
#include "rlcd.h"

RLCD_EXPORT("rlcd_build") void rlcd_build(int screen) {
    (void)screen;
    rlcd_title("ok");
    rlcd_row(1, "deeper", "", RLCD_CHEVRON);
}
RLCD_EXPORT("rlcd_event") void rlcd_event(int screen, int id, int value) {
    (void)id, (void)value;
    rlcd_push(screen + 1);
}
