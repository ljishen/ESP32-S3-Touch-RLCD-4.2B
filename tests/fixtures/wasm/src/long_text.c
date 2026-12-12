/* A 300-byte title. */
#include "rlcd.h"

static char text[300];

RLCD_EXPORT("rlcd_build") void rlcd_build(int screen) {
    (void)screen;
    rlcd_title_n(text, (int)sizeof text);
}
RLCD_EXPORT("rlcd_event") void rlcd_event(int screen, int id, int value) { (void)screen, (void)id, (void)value; }
