/* Adds a row while handling an event. */
#include "rlcd.h"

RLCD_EXPORT("rlcd_build") void rlcd_build(int screen) {
    (void)screen;
    rlcd_title("ok");
}
RLCD_EXPORT("rlcd_event") void rlcd_event(int screen, int id, int value) {
    (void)screen, (void)id, (void)value;
    rlcd_row(0, "", "", RLCD_NONE);
}
