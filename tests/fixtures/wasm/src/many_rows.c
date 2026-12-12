/* 65 rows. */
#include "rlcd.h"

RLCD_EXPORT("rlcd_build") void rlcd_build(int screen) {
    (void)screen;
    for (int i = 0; i < 65; ++i) rlcd_row(0, "", "", RLCD_NONE);
}
RLCD_EXPORT("rlcd_event") void rlcd_event(int screen, int id, int value) { (void)screen, (void)id, (void)value; }
