/* Does what an event's id says `value` times in one call: 1 loads, 2 saves,
 * 3 asks for the screen again. */
#include "rlcd.h"

static unsigned char data[16];

RLCD_EXPORT("rlcd_build") void rlcd_build(int screen) {
    (void)screen;
    rlcd_title("Storage");
}
RLCD_EXPORT("rlcd_event") void rlcd_event(int screen, int id, int value) {
    (void)screen;
    for (int i = 0; i < value; ++i) {
        if (id == 1) rlcd_load(data, sizeof data);
        if (id == 2) rlcd_save(data, sizeof data);
        if (id == 3) rlcd_reload();
    }
}
