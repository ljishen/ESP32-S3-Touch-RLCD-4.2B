/* 2048's rules, in plain C so the host's unit tests check the moves the game
 * runs. A board is 16 cells, row by row from the top-left, each the exponent
 * of its tile (1 is 2, 11 is 2048) or 0 when empty. */
#ifndef G2048_GAME_H
#define G2048_GAME_H

#define G_SIDE 4
#define G_CELLS (G_SIDE * G_SIDE)
#define G_WIN_EXP 11 /* 2048 */

enum { G_LEFT, G_RIGHT, G_UP, G_DOWN };

typedef struct {
    unsigned char cell[G_CELLS];
    unsigned score;
} g_board;

/* One tile's way in a move: from cell `from` to cell `to`, with exponent
 * `exp` before the move. Two tiles that merge both end at the same `to`. */
typedef struct {
    signed char from, to;
    unsigned char exp;
} g_slide;

typedef struct {
    g_slide slide[G_CELLS];
    int slides;        /* every tile on the board, moved or not */
    unsigned merged;   /* bit i: cell i holds a tile two merged into */
    unsigned gained;   /* the score the merges add */
} g_move;

/* The cell `k` steps from the edge a move toward `dir` packs tiles against,
 * on line `line` (a row for left and right, a column for up and down). */
static inline int g_cell(int dir, int line, int k) {
    switch (dir) {
    case G_LEFT: return line * G_SIDE + k;
    case G_RIGHT: return line * G_SIDE + (G_SIDE - 1 - k);
    case G_UP: return k * G_SIDE + line;
    default: return (G_SIDE - 1 - k) * G_SIDE + line;
    }
}

/* Moves every tile toward `dir`; two equal tiles that meet merge into one of
 * the next exponent, once a move, the pair nearest the edge first (2 2 2 to
 * the left is 4 2). Fills `out`, when given, with each tile's way, and
 * returns whether any tile moved: a move that changes nothing leaves the
 * board as it was and does not count. */
static inline int g_move_board(g_board* b, int dir, g_move* out) {
    g_board next = {{0}, b->score};
    g_move m = {{{0, 0, 0}}, 0, 0, 0};
    int moved = 0;
    for (int line = 0; line < G_SIDE; ++line) {
        int packed = 0;    /* tiles placed on this line */
        int open = 0;      /* the last placed tile may still merge */
        for (int k = 0; k < G_SIDE; ++k) {
            int from = g_cell(dir, line, k);
            int exp = b->cell[from];
            if (exp == 0) continue;
            int to;
            if (open && next.cell[g_cell(dir, line, packed - 1)] == exp) {
                to = g_cell(dir, line, packed - 1);
                next.cell[to] = (unsigned char)(exp + 1);
                m.merged |= 1u << to;
                m.gained += 1u << (exp + 1);
                open = 0;
                moved = 1;
            } else {
                to = g_cell(dir, line, packed++);
                next.cell[to] = (unsigned char)exp;
                open = 1;
                if (to != from) moved = 1;
            }
            m.slide[m.slides].from = (signed char)from;
            m.slide[m.slides].to = (signed char)to;
            m.slide[m.slides].exp = (unsigned char)exp;
            ++m.slides;
        }
    }
    if (!moved) return 0;
    next.score += m.gained;
    *b = next;
    if (out) *out = m;
    return 1;
}

/* Puts a 2 (nine times in ten) or a 4 in an empty cell, both chosen by
 * `random`; returns the cell, or -1 when the board is full. */
static inline int g_spawn(g_board* b, unsigned random) {
    int empty = 0;
    for (int i = 0; i < G_CELLS; ++i) empty += b->cell[i] == 0;
    if (empty == 0) return -1;
    int pick = (int)((random >> 8) % (unsigned)empty);
    for (int i = 0; i < G_CELLS; ++i) {
        if (b->cell[i] != 0) continue;
        if (pick-- == 0) {
            b->cell[i] = (random & 0xff) < 230 ? 1 : 2; /* 230 of 256: 9 in 10 */
            return i;
        }
    }
    return -1;
}

/* Whether any move would change the board. */
static inline int g_can_move(const g_board* b) {
    for (int i = 0; i < G_CELLS; ++i) {
        if (b->cell[i] == 0) return 1;
        if (i % G_SIDE < G_SIDE - 1 && b->cell[i] == b->cell[i + 1]) return 1;
        if (i + G_SIDE < G_CELLS && b->cell[i] == b->cell[i + G_SIDE]) return 1;
    }
    return 0;
}

static inline int g_max_exp(const g_board* b) {
    int most = 0;
    for (int i = 0; i < G_CELLS; ++i)
        if (b->cell[i] > most) most = b->cell[i];
    return most;
}

/* A new game: an empty board with two tiles. */
static inline void g_new(g_board* b, unsigned random1, unsigned random2) {
    for (int i = 0; i < G_CELLS; ++i) b->cell[i] = 0;
    b->score = 0;
    g_spawn(b, random1);
    g_spawn(b, random2);
}

#endif
