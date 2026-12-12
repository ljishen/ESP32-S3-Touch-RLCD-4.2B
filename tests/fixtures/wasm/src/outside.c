/* A title outside the app's memory. */
#include "rlcd.h"

RLCD_EXPORT("rlcd_build") void rlcd_build(int screen) {
    (void)screen;
    rlcd_title_n((const char*)0x7FFFFFF0, 16);
}
RLCD_EXPORT("rlcd_event") void rlcd_event(int screen, int id, int value) { (void)screen, (void)id, (void)value; }
