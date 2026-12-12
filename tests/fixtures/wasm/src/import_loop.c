/* Calls an import forever: each call counts as one instruction of the
 * budget, so a loop of imports spends far more time per instruction than
 * plain code does. */
#include "rlcd.h"

RLCD_EXPORT("rlcd_build") void rlcd_build(int screen) {
    (void)screen;
    for (;;) rlcd_log_n("x", 1);
}
RLCD_EXPORT("rlcd_event") void rlcd_event(int screen, int id, int value) { (void)screen, (void)id, (void)value; }
