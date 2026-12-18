/* Dodge: the example of API level 3. Blocks fall from the top, faster as the
 * game goes on; the player's ship follows the finger along the bottom and
 * must not be hit. Each block that falls past scores one. The best score is
 * kept with rlcd_save. The canvas guards its exit, since the finger is near
 * the bottom edge the whole game. */
#include "rlcd.h"
#include "ship.h"

#define W RLCD_CANVAS_WIDTH
#define H RLCD_CANVAS_HEIGHT
#define MAX_BLOCKS 24
#define SHIP_Y (H - 44) /* clear of the home indicator */
#define BLOCK_H 12
#define FIX 16 /* positions in 1/16 px */

enum { READY, PLAYING, OVER };
enum { SPRITE_SHIP = 0 };

struct block {
    int x, y, w, speed; /* y and speed in FIX; speed per second */
};

static struct block blocks[MAX_BLOCKS];
static int count;
static int state = READY;
static int ship_x = (W - SHIP_W) / 2;
static int score, best, unsaved;
static int until_next; /* ms to the next block */
static int played;     /* ms since the game began */
static int over_ms;    /* since the game ended: a touch right after does not start the next */

static unsigned rand_below(unsigned n) { return (unsigned)rlcd_random() % n; }

static void start(void) {
    count = 0;
    score = 0;
    played = 0;
    until_next = 0;
    state = PLAYING;
}

static void spawn(void) {
    if (count == MAX_BLOCKS) return;
    struct block* b = &blocks[count++];
    b->w = 16 + (int)rand_below(40);
    b->x = (int)rand_below((unsigned)(W - b->w));
    b->y = -BLOCK_H * FIX;
    /* 90 px/s at first, up to about 300 after a minute. */
    int base = 90 + played / 280;
    if (base > 300) base = 300;
    b->speed = (base + (int)rand_below(60)) * FIX;
}

static int hits(const struct block* b, int from) {
    return ship_hit(b->x - ship_x, b->w, BLOCK_H, from - SHIP_Y, b->y / FIX - SHIP_Y);
}

static void save_best(void) {
    if (unsaved && rlcd_save(&best, sizeof best) == 1) unsaved = 0;
}

static void step(int ms) {
    played += ms;
    until_next -= ms;
    if (until_next <= 0) {
        spawn();
        /* A block every 700 ms at first, every 250 ms after a minute. */
        int gap = 700 - played / 130;
        until_next = gap < 250 ? 250 : gap;
    }
    for (int i = 0; i < count;) {
        struct block* b = &blocks[i];
        int from = b->y / FIX;
        b->y += b->speed * ms / 1000;
        if (hits(b, from)) {
            state = OVER;
            over_ms = 0;
            if (score > best) {
                best = score;
                unsaved = 1;
            }
            return;
        }
        if (b->y / FIX >= H) {
            ++score;
            blocks[i] = blocks[--count];
        } else {
            ++i;
        }
    }
}

RLCD_EXPORT("rlcd_build") void rlcd_build(int screen) {
    (void)screen;
    static int loaded;
    if (!loaded) {
        loaded = 1;
        if (rlcd_load(&best, sizeof best) != (int)sizeof best) best = 0;
        rlcd_sprite_set(SPRITE_SHIP, SHIP_W, SHIP_H, ship);
    }
    rlcd_canvas(RLCD_CANVAS_GUARD_EXIT);
}

RLCD_EXPORT("rlcd_event") void rlcd_event(int screen, int id, int value) { (void)screen, (void)id, (void)value; }

RLCD_EXPORT("rlcd_visible") void rlcd_visible(int screen, int shown) {
    (void)screen;
    if (!shown) save_best();
}

RLCD_EXPORT("rlcd_frame") void rlcd_frame(int screen, int ms) {
    (void)screen;
    char digits[12];
    /* A late frame (a slow pass of the system) moves as a short one, so a
     * block does not jump a long way down at once and end the game where the
     * player had no frame to see it coming. */
    if (ms > 50) ms = 50;
    if (state == PLAYING) step(ms);
    if (state == OVER) over_ms += ms;
    /* rlcd_save in a frame keeps one save in RLCD_FRAME_SAVE_INTERVAL_MS: try
     * until it does, and once more in rlcd_visible, which has no such limit,
     * since the app may be closed before the next frame. */
    save_best();

    for (int i = 0; i < count; ++i) rlcd_fill(blocks[i].x, blocks[i].y / FIX, blocks[i].w, BLOCK_H, RLCD_INK);
    rlcd_sprite(SPRITE_SHIP, ship_x, SHIP_Y, RLCD_INK);
    rlcd_line(0, SHIP_Y + SHIP_H + 2, W - 1, SHIP_Y + SHIP_H + 2, RLCD_INK);

    rlcd_text(10, 8, rlcd_itoa(score, digits), RLCD_TEXT_TITLE, RLCD_INK);
    if (state != PLAYING) {
        rlcd_fill(90, 70, 220, 120, RLCD_PAPER);
        rlcd_frame_rect(90, 70, 220, 120, RLCD_INK);
        rlcd_text(110, 84, state == READY ? rlcd_tr("躲方块", "Dodge") : rlcd_tr("游戏结束", "Game Over"),
                  RLCD_TEXT_TITLE, RLCD_INK);
        rlcd_text(110, 118, rlcd_tr("最高", "Best"), RLCD_TEXT_BODY, RLCD_INK);
        rlcd_text(170, 118, rlcd_itoa(best, digits), RLCD_TEXT_BODY, RLCD_INK);
        rlcd_text(110, 150, state == READY ? rlcd_tr("触摸开始", "Touch to Start") : rlcd_tr("触摸重来", "Touch to Play Again"),
                  RLCD_TEXT_BODY, RLCD_INK);
    }
}

RLCD_EXPORT("rlcd_touch") void rlcd_touch(int screen, int phase, int x, int y) {
    (void)screen, (void)y;
    if (phase == RLCD_TOUCH_DOWN && (state == READY || (state == OVER && over_ms > 600))) start();
    if (phase == RLCD_TOUCH_DOWN || phase == RLCD_TOUCH_MOVE) {
        ship_x = x - SHIP_W / 2;
        if (ship_x < 0) ship_x = 0;
        if (ship_x > W - SHIP_W) ship_x = W - SHIP_W;
    }
}
