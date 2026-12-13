/* Shows the last answer. Ask: a confirmation; on Cancel it pushes screen 1
 * and asks again. Type: an input of at most 4 bytes starting with two
 * Chinese characters (6 bytes). */
#include "rlcd.h"

static int last = 99;

RLCD_EXPORT("rlcd_build") void rlcd_build(int screen) {
    char digits[12];
    rlcd_title(screen == 0 ? "answers" : "pushed");
    rlcd_row(1, "Ask", rlcd_itoa(last, digits), RLCD_NONE);
    rlcd_row(2, "Type", "", RLCD_NONE);
}
RLCD_EXPORT("rlcd_event") void rlcd_event(int screen, int id, int value) {
    (void)screen, (void)value;
    if (id == 1) rlcd_confirm(1, "Sure?", "", "", 0);
    if (id == 2) rlcd_input(2, "Text", "\xe5\xbe\x88\xe9\x95\xbf", 4);
}
RLCD_EXPORT("rlcd_answer") void rlcd_answer(int tag, int choice) {
    last = choice;
    if (tag == 1 && choice == 0) {
        rlcd_push(1);
        rlcd_confirm(1, "Again?", "", "", 0);
    }
    rlcd_reload();
}
