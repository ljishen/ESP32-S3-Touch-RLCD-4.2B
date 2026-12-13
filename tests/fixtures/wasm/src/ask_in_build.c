/* Asks a question while describing its screen. */
#include "rlcd.h"

RLCD_EXPORT("rlcd_build") void rlcd_build(int screen) {
    (void)screen;
    rlcd_menu(1, "?", "a\nb");
}
RLCD_EXPORT("rlcd_event") void rlcd_event(int screen, int id, int value) { (void)screen, (void)id, (void)value; }
RLCD_EXPORT("rlcd_answer") void rlcd_answer(int tag, int choice) { (void)tag, (void)choice; }
