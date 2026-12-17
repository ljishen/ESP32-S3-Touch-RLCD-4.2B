/* Level 3, each screen breaking one rule of the canvas: 1 draws in rlcd_build,
 * 2 makes more than RLCD_MIN_DRAW_CALLS drawing calls in a frame, 3 draws in
 * colour 2, 4 asks for text size 3, 5 for a frame every 0 beats, 6 makes a
 * canvas with unknown flags, 7 draws a disc of radius RLCD_MAX_RADIUS + 1,
 * 8 draws sprite 3, never set, 9 sets sprite RLCD_MIN_SPRITES, 10 sets one
 * RLCD_MIN_SPRITE_SIZE + 1 wide, 11 sets one with a byte too few, 12 sets
 * sprite 0 again after drawing it. Screen 0 is a well-behaved canvas. */
#include "rlcd.h"

RLCD_EXPORT("rlcd_build") void rlcd_build(int screen) {
    if (screen == 1) rlcd_fill(0, 0, 1, 1, RLCD_INK);
    rlcd_canvas(screen == 6 ? 2 : 0);
}
RLCD_EXPORT("rlcd_event") void rlcd_event(int screen, int id, int value) { (void)screen, (void)id, (void)value; }
RLCD_EXPORT("rlcd_frame") void rlcd_frame(int screen, int ms) {
    (void)ms;
    if (screen == 2) {
        for (int i = 0; i <= RLCD_MIN_DRAW_CALLS; ++i) rlcd_fill(i, 0, 1, 1, RLCD_INK);
    }
    if (screen == 3) rlcd_disc(10, 10, 5, 2);
    if (screen == 4) rlcd_text(0, 0, "x", 3, RLCD_INK);
    if (screen == 5) rlcd_frame_every(0);
    if (screen == 7) rlcd_disc(0, 0, RLCD_MAX_RADIUS + 1, RLCD_INK);
    static const unsigned char bits[(RLCD_MIN_SPRITE_SIZE + 1 + 7) / 8];
    if (screen == 8) rlcd_sprite(3, 0, 0, RLCD_INK);
    if (screen == 9) rlcd_sprite_set(RLCD_MIN_SPRITES, 1, 1, bits);
    if (screen == 10) rlcd_sprite_set(0, RLCD_MIN_SPRITE_SIZE + 1, 1, bits);
    if (screen == 11) rlcd_sprite_set_n(0, 8, 2, bits, 1);
    if (screen == 12) {
        rlcd_sprite_set(0, 1, 1, bits);
        rlcd_sprite(0, 0, 0, RLCD_INK);
        rlcd_sprite_set(0, 1, 1, bits);
    }
    rlcd_ring(200, 150, 20, RLCD_INK);
}
