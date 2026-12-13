/* A menu with an empty option. */
#include "rlcd.h"

RLCD_EXPORT("rlcd_build") void rlcd_build(int screen) { (void)screen; }
RLCD_EXPORT("rlcd_event") void rlcd_event(int screen, int id, int value) {
    (void)screen, (void)id, (void)value;
    rlcd_menu(1, "?", "a\n\nb");
}
RLCD_EXPORT("rlcd_answer") void rlcd_answer(int tag, int choice) { (void)tag, (void)choice; }
