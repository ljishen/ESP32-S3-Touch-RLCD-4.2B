/* Dodge's ship: its picture and whether a block hits it, in plain C so the
 * host's unit tests check the hit test the game runs. */
#ifndef DODGE_SHIP_H
#define DODGE_SHIP_H

#define SHIP_W 24
#define SHIP_H 16

/* 24 x 16, rows of 3 bytes, the leftmost pixel in the top bit: a ship
 * pointing up. */
static const unsigned char ship[SHIP_H * 3] = {
    0x00, 0x18, 0x00, 0x00, 0x3c, 0x00, 0x00, 0x3c, 0x00, 0x00, 0x7e, 0x00,
    0x00, 0x7e, 0x00, 0x00, 0xff, 0x00, 0x01, 0xff, 0x80, 0x03, 0xe7, 0xc0,
    0x07, 0xe7, 0xe0, 0x0f, 0xff, 0xf0, 0x1f, 0xff, 0xf8, 0x3f, 0xff, 0xfc,
    0x7f, 0xff, 0xfe, 0xff, 0x3c, 0xff, 0xfc, 0x18, 0x3f, 0xf0, 0x00, 0x0f,
};

/* Whether a block `w` x `h` px, `x` px right of the ship's left edge, whose top
 * moved from row `from` to row `to` (rows from the ship's top) in a frame, is
 * over a drawn pixel of the ship or passed one with its bottom edge. Not only
 * where it ends: the wingtips are 3 px tall at the outer columns, and a block
 * falls up to 18 px in a frame (360 px/s in the longest frame, 50 ms). Not the
 * rows its top left behind either: the ship moves under them between frames,
 * after the block has gone by. */
static inline int ship_hit(int x, int w, int h, int from, int to) {
    int c0 = x < 0 ? 0 : x, c1 = x + w > SHIP_W ? SHIP_W : x + w;
    if (c0 >= c1) return 0;
    unsigned cols = ((1u << (c1 - c0)) - 1) << (SHIP_W - c1);
    int top = from + h < to ? from + h : to, bottom = to + h;
    if (top < 0) top = 0;
    if (bottom > SHIP_H) bottom = SHIP_H;
    for (int r = top; r < bottom; ++r) {
        unsigned row = (unsigned)ship[r * 3] << 16 | (unsigned)ship[r * 3 + 1] << 8 | ship[r * 3 + 2];
        if (row & cols) return 1;
    }
    return 0;
}

#endif
