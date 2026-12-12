/* Runs forever: stopped by the instruction budget. */
#include "rlcd.h"

static volatile int spins;

RLCD_EXPORT("rlcd_build") void rlcd_build(int screen) {
    (void)screen;
    for (;;) ++spins;
}
RLCD_EXPORT("rlcd_event") void rlcd_event(int screen, int id, int value) { (void)screen, (void)id, (void)value; }
