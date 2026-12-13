/* Sets a timer but does not export rlcd_timer: refused at load. */
#include "rlcd.h"

RLCD_EXPORT("rlcd_build") void rlcd_build(int screen) { (void)screen; }
RLCD_EXPORT("rlcd_event") void rlcd_event(int screen, int id, int value) {
    (void)screen, (void)id, (void)value;
    rlcd_set_timer(1000);
}
