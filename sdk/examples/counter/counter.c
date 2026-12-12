/* Counter: the example installed app. Screen 0 shows the count with Add,
 * Reset, a Double switch (Add counts two) and Details; Details pushes screen
 * 1, which shows the count again and Back. */
#include "rlcd.h"

enum { SCREEN_ROOT = 0, SCREEN_DETAILS = 1 };
enum { ROW_ADD = 2, ROW_RESET = 3, ROW_DETAILS = 4, ROW_DOUBLE = 5, ROW_BACK = 6 };

static int count;
static int doubled;

static void count_row(void) {
    char digits[12];
    rlcd_row(0, rlcd_tr("计数", "Count"), rlcd_itoa(count, digits), RLCD_NONE);
}

RLCD_EXPORT("rlcd_build") void rlcd_build(int screen) {
    if (screen == SCREEN_DETAILS) {
        rlcd_title(rlcd_tr("详情", "Details"));
        rlcd_section("", "");
        count_row();
        rlcd_row(ROW_BACK, rlcd_tr("返回", "Back"), "", RLCD_NONE);
        return;
    }
    rlcd_title(rlcd_tr("计数器", "Counter"));
    rlcd_section("", "");
    count_row();
    rlcd_row(ROW_ADD, rlcd_tr("加一", "Add"), "", RLCD_NONE);
    rlcd_row(ROW_RESET, rlcd_tr("清零", "Reset"), "", RLCD_NONE);
    rlcd_section(rlcd_tr("设置", "Options"), rlcd_tr("打开后每次加二。", "Add counts two when on."));
    rlcd_row(ROW_DOUBLE, rlcd_tr("加倍", "Double"), "", doubled ? RLCD_SWITCH_ON : RLCD_SWITCH_OFF);
    rlcd_row(ROW_DETAILS, rlcd_tr("详情", "Details"), "", RLCD_CHEVRON);
}

RLCD_EXPORT("rlcd_event") void rlcd_event(int screen, int id, int value) {
    (void)screen;
    switch (id) {
    case ROW_ADD:
        count += doubled ? 2 : 1;
        rlcd_reload();
        break;
    case ROW_RESET:
        count = 0;
        rlcd_reload();
        break;
    case ROW_DOUBLE:
        doubled = value;
        rlcd_reload();
        break;
    case ROW_DETAILS:
        rlcd_push(SCREEN_DETAILS);
        break;
    case ROW_BACK:
        rlcd_pop();
        break;
    }
}
