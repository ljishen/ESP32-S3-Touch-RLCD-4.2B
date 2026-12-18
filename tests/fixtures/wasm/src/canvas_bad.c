/* Level 3, each screen breaking one rule of the canvas: 1 draws in rlcd_build,
 * 2 makes more than RLCD_MIN_DRAW_CALLS drawing calls in a frame, 3 draws in
 * colour 2, 4 asks for text size 3, 5 for a frame every 0 beats, 6 makes a
 * canvas with unknown flags, 7 draws a disc of radius RLCD_MAX_RADIUS + 1,
 * 8 draws sprite 3, never set, 9 sets sprite RLCD_MIN_SPRITES, 10 sets one
 * RLCD_MIN_SPRITE_SIZE + 1 wide, 11 sets one with a byte too few, 12 sets
 * sprite 0 again after drawing it, 13 draws 20 lines from top to bottom, over
 * RLCD_MIN_FRAME_DRAW_US as RLCD_DRAW_NS_* count them, 15 the same 20 lines
 * left of the canvas, 17 draws a 1 x 128 sprite RLCD_MIN_DRAW_CALLS times,
 * counted by its rows, 18 asks for a frame every RLCD_MAX_FRAME_BEATS + 1
 * beats. Screens 0, 14 (19 such lines, under it), 16 (120 empty full-height
 * fills) and 19 (a frame every RLCD_MAX_FRAME_BEATS beats) are well-behaved
 * canvases. */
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
    if (screen == 18) rlcd_frame_every(RLCD_MAX_FRAME_BEATS + 1);
    if (screen == 19) rlcd_frame_every(RLCD_MAX_FRAME_BEATS);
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
    if (screen == 13 || screen == 14) {
        for (int i = 0; i < (screen == 13 ? 20 : 19); ++i) rlcd_line(i, 0, 399 - i, RLCD_CANVAS_HEIGHT - 1, RLCD_INK);
        return;
    }
    if (screen == 15) {
        for (int i = 0; i < 20; ++i) rlcd_line(-100 - i, 0, -100, RLCD_CANVAS_HEIGHT - 1, RLCD_INK);
        return;
    }
    if (screen == 17) {
        static const unsigned char tall[128];
        rlcd_sprite_set(1, 1, 128, tall);
        for (int i = 0; i < RLCD_MIN_DRAW_CALLS; ++i) rlcd_sprite(1, i % 400, 0, RLCD_INK);
        return;
    }
    if (screen == 16) {
        for (int i = 0; i < 120; ++i) rlcd_fill(i, 0, 0, RLCD_CANVAS_HEIGHT, RLCD_INK);
        return;
    }
    rlcd_ring(200, 150, 20, RLCD_INK);
}
