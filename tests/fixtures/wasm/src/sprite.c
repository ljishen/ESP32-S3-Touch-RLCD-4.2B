/* Level 3 sprites. Screen 0 is a canvas: sprite 0 is an 8 x 8 outline,
 * drawn at (10, 10) and at (-4, 290), half past the left edge, under a
 * 1-pixel ink line along the top. A touch up sets sprite 0 again, filled;
 * one in the bottom-right corner sets it 16 x 16, filled. */
#include "rlcd.h"

static const unsigned char outline[8] = {0xff, 0x81, 0x81, 0x81, 0x81, 0x81, 0x81, 0xff};
static const unsigned char filled[8] = {0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff};
static const unsigned char large[32] = {0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
                                        0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
                                        0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff};

RLCD_EXPORT("rlcd_build") void rlcd_build(int screen) {
    (void)screen;
    rlcd_sprite_set(0, 8, 8, outline);
    rlcd_canvas(0);
}
RLCD_EXPORT("rlcd_event") void rlcd_event(int screen, int id, int value) { (void)screen, (void)id, (void)value; }
RLCD_EXPORT("rlcd_frame") void rlcd_frame(int screen, int ms) {
    (void)screen, (void)ms;
    rlcd_sprite(0, 10, 10, RLCD_INK);
    rlcd_sprite(0, -4, 290, RLCD_INK);
    rlcd_line(0, 0, 399, 0, RLCD_INK);
}
RLCD_EXPORT("rlcd_touch") void rlcd_touch(int screen, int p, int x, int y) {
    (void)screen;
    if (p == RLCD_TOUCH_UP && x > 350 && y > 250) {
        rlcd_sprite_set(0, 16, 16, large);
    } else if (p == RLCD_TOUCH_UP) {
        rlcd_sprite_set(0, 8, 8, filled);
    }
}
