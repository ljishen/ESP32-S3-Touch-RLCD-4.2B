/* Level 3. Screen 0 is a canvas that guards its exit: each frame fills a 10 x
 * 10 square at the last touch (20, 20 before one), a 1-pixel ink line
 * along the top, and a fill from far past the left edge that shows as x 0 to
 * 99 of the bottom 10 rows. A touch up in the bottom-right corner pushes screen 1, a list
 * of what the canvas saw, whose row "again" pushes the canvas over it; one in
 * the top-right corner asks for a frame every 2 beats. */
#include "rlcd.h"

static int frames, last_ms, touches, phase = -1, tx = 20, ty = 20, slow;
static char phases[9];  /* the last 8 phases, oldest first, as digits */

RLCD_EXPORT("rlcd_build") void rlcd_build(int screen) {
    char digits[12];
    if (screen == 0) {
        rlcd_canvas(RLCD_CANVAS_GUARD_EXIT);
        return;
    }
    rlcd_title("seen");
    rlcd_row(0, "frames", rlcd_itoa(frames, digits), RLCD_NONE);
    rlcd_row(0, "last ms", rlcd_itoa(last_ms, digits), RLCD_NONE);
    rlcd_row(0, "touches", rlcd_itoa(touches, digits), RLCD_NONE);
    rlcd_row(0, "phase", rlcd_itoa(phase, digits), RLCD_NONE);
    rlcd_row(0, "phases", phases, RLCD_NONE);
    rlcd_row(1, "again", "", RLCD_CHEVRON);
}
RLCD_EXPORT("rlcd_event") void rlcd_event(int screen, int id, int value) {
    (void)screen, (void)value;
    if (id == 1) rlcd_push(0);
}
RLCD_EXPORT("rlcd_frame") void rlcd_frame(int screen, int ms) {
    (void)screen;
    ++frames;
    last_ms = ms;
    rlcd_line(0, 0, 399, 0, RLCD_INK);
    rlcd_fill(tx, ty, 10, 10, RLCD_INK);
    rlcd_text(100, 100, slow ? "slow" : "fast", RLCD_TEXT_BODY, RLCD_INK);
    rlcd_fill(-5000, 290, 5100, 10, RLCD_INK);
}
RLCD_EXPORT("rlcd_touch") void rlcd_touch(int screen, int p, int x, int y) {
    (void)screen;
    ++touches;
    phase = p;
    int n = rlcd_strlen(phases);
    if (n == 8) {
        for (int i = 0; i < 7; ++i) phases[i] = phases[i + 1];
        n = 7;
    }
    phases[n] = (char)('0' + p);
    phases[n + 1] = '\0';
    tx = x;
    ty = y;
    if (p == RLCD_TOUCH_UP && x > 350 && y > 250) rlcd_push(1);
    if (p == RLCD_TOUCH_UP && x > 350 && y < 50) {
        slow = 1;
        rlcd_frame_every(2);
    }
}
