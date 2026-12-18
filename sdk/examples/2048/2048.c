/* 2048: slide the tiles with a swipe; two equal tiles that meet merge into
 * their sum, and a new 2 or 4 comes after each move. The board, its score,
 * one move to undo and the best score are kept with rlcd_save, so a game goes
 * on where it was left.
 *
 * Tiles slide for SLIDE_MS, then a merged tile swells and settles and the new
 * one grows in. A swipe during that finishes it at once and moves on: input
 * never waits for an animation. A swipe that moves nothing nudges the tiles
 * toward it and back.
 *
 * One bit has no colours for the values, so weight stands in: 2, 4 and 8 are
 * paper tiles with a heavier outline each, 16 to 64 ink, 128 to 1024 ink with
 * a paper ring inside, 2048 and over with a dithered glow round them too. */
#include "rlcd.h"

#include "art.h"
#include "game.h"

#define W RLCD_CANVAS_WIDTH
#define H RLCD_CANVAS_HEIGHT

/* The board on the left, the score and buttons in a column on its right. */
#define BX 12
#define BY 10
#define GAP 8
#define PITCH (TILE + GAP)
#define BS (G_SIDE * PITCH + GAP) /* 272 */
#define PX (BX + BS + 14)         /* the column's left edge */
#define BUTTON_R 20
#define BUTTON_Y 256
#define NEW_X (PX + BUTTON_R)
#define UNDO_X (W - 12 - BUTTON_R)

#define SLIDE_MS 120
#define POP_MS 200
#define GROW_MS 200
#define BUMP_MS 180
#define GAIN_MS 700
#define ASK_AFTER_MS 400 /* a game's end is asked once its board has been seen */
#define SWIPE_PX 16
/* A still board draws a frame every IDLE_BEATS beats after IDLE_AFTER_MS: a
 * quarter of the work while the game sits open. A frame already armed comes on
 * the old beat, and the moves of a touch and its drawing wait for it (sdk
 * rlcd.h, rlcd_touch), so the first swipe after a pause may show up to
 * (IDLE_BEATS - 1) beats late; a game being played never waits. */
#define IDLE_AFTER_MS 2000
#define IDLE_BEATS 4
/* A game played without a pause is saved anyway after this long, one hitch
 * (rlcd_frame) against all of it lost to a reset. */
#define SAVE_AFTER_MS 60000

/* Sprites: the glyphs, set by set, then the pictures of art.h. */
#define SPRITE_ART (GLYPH_SETS * GLYPH_CHARS)
_Static_assert(SPRITE_ART + ART_COUNT <= RLCD_MIN_SPRITES, "more sprites than any firmware keeps");
_Static_assert(BS + BY <= H - 18, "the board reaches the home indicator");

enum { TAG_NEW = 1, TAG_OVER, TAG_WIN };
enum { ASK_NONE, ASK_OVER, ASK_WIN };
enum { BUTTON_NONE, BUTTON_NEW, BUTTON_UNDO };

/* What rlcd_save keeps. */
struct saved {
    unsigned char magic[4];
    unsigned char cell[G_CELLS], undo_cell[G_CELLS];
    unsigned score, undo_score, best;
    unsigned char has_undo, won, pad[2];
};
static const unsigned char kMagic[4] = {'2', '0', '4', '8'};

static g_board board, undo_board;
static int has_undo, won, over;
static unsigned best;
static int unsaved, unsaved_ms;

static int ask, ask_wait; /* the question the game will put, and for how long it has waited */

static struct {
    int on, t;
    g_move move;
    unsigned spawned;
} anim;
static struct {
    int on, t, dir;
} bump;
static struct {
    int on, t;
    unsigned value;
} gain;

static struct {
    int down, x, y, swiped, button, inside;
} touch;

static int still_ms, beats = 1;

static void frame_every(int want) {
    if (want != beats) rlcd_frame_every(want);
    beats = want;
}

static unsigned char sprite_w[RLCD_MIN_SPRITES], sprite_h[RLCD_MIN_SPRITES];

/* ---- Drawing within the frame's budget ----
 * The runtime stops an app whose frame passes RLCD_MIN_DRAW_CALLS calls or
 * RLCD_MIN_FRAME_DRAW_US of drawing as RLCD_DRAW_NS_* count it. A full board
 * in motion stays well under both; these count the same way and leave out
 * what would pass, so a board no test reached loses a detail, never the game. */
static long long frame_ns;
static int frame_calls, over_budget_logged;

static int afford(int top, int bottom, long long per_row) {
    if (top < 0) top = 0;
    if (bottom > H) bottom = H;
    long long ns = RLCD_DRAW_NS_CALL + (bottom > top ? bottom - top : 0) * per_row;
    if (frame_calls >= RLCD_MIN_DRAW_CALLS || frame_ns + ns > RLCD_MIN_FRAME_DRAW_US * 1000LL) {
        if (!over_budget_logged) rlcd_log("2048: a frame reached the drawing budget");
        over_budget_logged = 1;
        return 0;
    }
    ++frame_calls;
    frame_ns += ns;
    return 1;
}

static void fill(int x, int y, int w, int h, int color) {
    if (w > 0 && h > 0 && afford(y, y + h, RLCD_DRAW_NS_FILL_ROW)) rlcd_fill(x, y, w, h, color);
}

static void disc(int cx, int cy, int r, int color) {
    if (afford(cy - r, cy + r + 1, RLCD_DRAW_NS_DISC_ROW)) rlcd_disc(cx, cy, r, color);
}

static void ring(int cx, int cy, int r, int color) {
    if (afford(cy - r, cy + r + 1, RLCD_DRAW_NS_RING_ROW)) rlcd_ring(cx, cy, r, color);
}

static void text(int x, int y, const char* s, int size, int color) {
    int len = rlcd_strlen(s);
    if (frame_calls < RLCD_MIN_DRAW_CALLS &&
        frame_ns + RLCD_DRAW_NS_CALL + (long long)len * RLCD_DRAW_NS_TEXT_BYTE <= RLCD_MIN_FRAME_DRAW_US * 1000LL) {
        ++frame_calls;
        frame_ns += RLCD_DRAW_NS_CALL + (long long)len * RLCD_DRAW_NS_TEXT_BYTE;
        rlcd_text_n(x, y, s, len, size, color);
    }
}

static void sprite(int id, int x, int y, int color) {
    if (afford(y, y + sprite_h[id], RLCD_DRAW_NS_SPRITE_ROW + sprite_w[id] * RLCD_DRAW_NS_SPRITE_PIXEL))
        rlcd_sprite(id, x, y, color);
}

static void set_sprite(int id, int w, int h, const unsigned char* bits) {
    sprite_w[id] = (unsigned char)w;
    sprite_h[id] = (unsigned char)h;
    rlcd_sprite_set(id, w, h, bits);
}

/* A rounded rectangle as rlcd_disc rounds: art.h's tiles are this shape. */
static void rrect(int x, int y, int w, int h, int r, int color) {
    if (w <= 0 || h <= 0) return;
    if (r > (w - 1) / 2) r = (w - 1) / 2;
    if (r > (h - 1) / 2) r = (h - 1) / 2;
    if (r <= 0) {
        fill(x, y, w, h, color);
        return;
    }
    fill(x + r, y, w - 2 * r, h, color);
    fill(x, y + r, w, h - 2 * r, color);
    disc(x + r, y + r, r, color);
    disc(x + w - 1 - r, y + r, r, color);
    disc(x + r, y + h - 1 - r, r, color);
    disc(x + w - 1 - r, y + h - 1 - r, r, color);
}

/* ---- Numbers in the game's own digits ---- */
static int glyph_gap(int set) { return set == 0 ? 2 : 1; }

static int glyph_index(char c) { return c == '+' ? 10 : c - '0'; }

static int number_width(const char* s, int set) {
    int w = 0;
    for (int i = 0; s[i]; ++i) w += glyph_width[set][glyph_index(s[i])] + (i ? glyph_gap(set) : 0);
    return w;
}

static void draw_number(int x, int y, const char* s, int set, int color) {
    for (int i = 0; s[i]; ++i) {
        int g = glyph_index(s[i]);
        sprite(set * GLYPH_CHARS + g, x, y, color);
        x += glyph_width[set][g] + glyph_gap(set);
    }
}

/* ---- Easing, u and the result in 1/1024 ---- */
static int ease_out_cubic(int u) {
    long long v = 1024 - u;
    return 1024 - (int)(v * v * v / (1024 * 1024));
}

/* Past 1 and back, for a tile that grows in: overshoots by about 5 %. */
static int ease_out_back(int u) {
    long long v = u - 1024; /* -1024..0 */
    /* 1 + 2.2 v^3 + 1.2 v^2, with c1 = 1.2 */
    return 1024 + (int)(v * v * v * 2253 / (1024LL * 1024 * 1024)) + (int)(v * v * 1229 / (1024LL * 1024));
}

static int progress(int t, int span) { return t <= 0 ? 0 : t >= span ? 1024 : t * 1024 / span; }

/* ---- Tiles ---- */
static int cell_x(int i) { return BX + GAP + (i % G_SIDE) * PITCH; }
static int cell_y(int i) { return BY + GAP + (i / G_SIDE) * PITCH; }

/* A tile of exponent `exp`, `size` px square at (x, y). At TILE it is drawn
 * from sprites; scaling, from fills and discs of the same shape.
 * `on_tone`: the tile may be over a dotted empty cell, which a paper tile
 * must cover. */
static void draw_tile(int x, int y, int exp, int size, int on_tone) {
    int paper = exp <= 3, ringed = exp >= 7, glow = exp >= G_WIN_EXP;
    if (size == TILE) {
        if (glow) sprite(SPRITE_ART + ART_HALO, x - HALO, y - HALO, RLCD_INK);
        if (paper) {
            if (on_tone) sprite(SPRITE_ART + ART_TILE, x, y, RLCD_PAPER);
            sprite(SPRITE_ART + ART_OUTLINE1 + exp - 1, x, y, RLCD_INK);
        } else {
            sprite(SPRITE_ART + ART_TILE, x, y, RLCD_INK);
            if (ringed) sprite(SPRITE_ART + ART_RING, x, y, RLCD_PAPER);
        }
    } else {
        int r = size >= TILE ? TILE_R : TILE_R * size / TILE;
        rrect(x, y, size, size, r, RLCD_INK);
        if (paper) {
            rrect(x + exp, y + exp, size - 2 * exp, size - 2 * exp, r - exp, RLCD_PAPER);
        } else if (ringed && size >= TILE - 8) {
            int in = RING_INSET;
            rrect(x + in, y + in, size - 2 * in, size - 2 * in, r - in, RLCD_PAPER);
            rrect(x + in + 1, y + in + 1, size - 2 * in - 2, size - 2 * in - 2, r - in - 1, RLCD_INK);
        }
    }
    /* Digits once the tile has room for them; they do not scale. */
    if (size < TILE * 3 / 4) return;
    char digits[12];
    rlcd_itoa(1 << exp, digits);
    int len = rlcd_strlen(digits);
    int set = len <= 2 ? 0 : len == 3 ? 1 : len == 4 ? 2 : 3;
    draw_number(x + (size - number_width(digits, set)) / 2, y + (size - glyph_cap[set]) / 2, digits, set,
                paper ? RLCD_INK : RLCD_PAPER);
}

/* The tile in cell `cell`, `size` px square and centred on the cell, moved by (dx, dy). */
static void draw_cell_tile(int cell, int exp, int size, int dx, int dy, int on_tone) {
    int off = (TILE - size) / 2;
    draw_tile(cell_x(cell) + off + dx, cell_y(cell) + off + dy, exp, size, on_tone);
}

static void draw_board(void) {
    /* The outline: corners from art.h, straight edges filled. */
    int r = BOARD_R, far = BS - BOARD_R;
    sprite(SPRITE_ART + ART_CORNER_TL, BX, BY, RLCD_INK);
    sprite(SPRITE_ART + ART_CORNER_TR, BX + far, BY, RLCD_INK);
    sprite(SPRITE_ART + ART_CORNER_BL, BX, BY + far, RLCD_INK);
    sprite(SPRITE_ART + ART_CORNER_BR, BX + far, BY + far, RLCD_INK);
    fill(BX + r, BY, BS - 2 * r, 1, RLCD_INK);
    fill(BX + r, BY + BS - 1, BS - 2 * r, 1, RLCD_INK);
    fill(BX, BY + r, 1, BS - 2 * r, RLCD_INK);
    fill(BX + BS - 1, BY + r, 1, BS - 2 * r, RLCD_INK);

    int sliding = anim.on && anim.t < SLIDE_MS;
    int after = anim.t - SLIDE_MS;
    int dx = 0, dy = 0;
    if (bump.on) {
        int u = progress(bump.t, BUMP_MS);
        int d = (int)(6LL * 4 * u * (1024 - u) / (1024 * 1024)); /* 0, up to 6 px, 0 */
        dx = bump.dir == G_LEFT ? -d : bump.dir == G_RIGHT ? d : 0;
        dy = bump.dir == G_UP ? -d : bump.dir == G_DOWN ? d : 0;
    }
    /* A dotted empty cell wherever a tile does not cover its own whole. */
    for (int i = 0; i < G_CELLS; ++i) {
        int growing = anim.on && (anim.spawned >> i & 1);
        if (sliding || bump.on || growing || board.cell[i] == 0)
            sprite(SPRITE_ART + ART_CELL, cell_x(i), cell_y(i), RLCD_INK);
    }
    if (sliding) {
        int e = ease_out_cubic(progress(anim.t, SLIDE_MS));
        /* Tiles that stay first, so those that slide pass over them. */
        for (int pass = 0; pass < 2; ++pass) {
            for (int k = 0; k < anim.move.slides; ++k) {
                const g_slide* s = &anim.move.slide[k];
                if ((s->from != s->to) != pass) continue;
                int x = cell_x(s->from) + (cell_x(s->to) - cell_x(s->from)) * e / 1024;
                int y = cell_y(s->from) + (cell_y(s->to) - cell_y(s->from)) * e / 1024;
                draw_tile(x, y, s->exp, TILE, 1);
            }
        }
        return;
    }
    for (int i = 0; i < G_CELLS; ++i) {
        if (board.cell[i] == 0) continue;
        int size = TILE;
        if (anim.on && (anim.spawned >> i & 1)) {
            /* From 30 % of the cell, past its size and back. */
            size = TILE * 3 / 10 + (TILE * 7 / 10) * ease_out_back(progress(after, GROW_MS)) / 1024;
        } else if (anim.on && (anim.move.merged >> i & 1)) {
            int u = progress(after, POP_MS);
            size = TILE + (int)(8LL * 4 * u * (1024 - u) / (1024 * 1024)) / 2 * 2; /* even: stays centred */
        }
        draw_cell_tile(i, board.cell[i], size, dx, dy, bump.on || size < TILE);
    }
}

/* ---- The column on the right ---- */
static void draw_button(int which, int cx) {
    int pressed = touch.button == which && touch.inside;
    int g = BUTTON_GLYPH / 2;
    if (which == BUTTON_NEW) {
        /* Filled: the main action. Pressed, it inverts. */
        disc(cx, BUTTON_Y, BUTTON_R, RLCD_INK);
        if (pressed) disc(cx, BUTTON_Y, BUTTON_R - 1, RLCD_PAPER);
        sprite(SPRITE_ART + ART_RESTART, cx - g, BUTTON_Y - g, pressed ? RLCD_INK : RLCD_PAPER);
    } else if (!has_undo) {
        ring(cx, BUTTON_Y, BUTTON_R, RLCD_INK);
        sprite(SPRITE_ART + ART_UNDO_DIM, cx - g, BUTTON_Y - g, RLCD_INK);
    } else {
        if (pressed) {
            disc(cx, BUTTON_Y, BUTTON_R, RLCD_INK);
        } else {
            ring(cx, BUTTON_Y, BUTTON_R, RLCD_INK);
        }
        sprite(SPRITE_ART + ART_UNDO, cx - g, BUTTON_Y - g, pressed ? RLCD_PAPER : RLCD_INK);
    }
}

static void draw_column(void) {
    char digits[12];
    draw_number(PX, 14, "2048", 0, RLCD_INK);

    text(PX, 56, rlcd_tr("分数", "Score"), RLCD_TEXT_BODY, RLCD_INK);
    rlcd_itoa((int)board.score, digits);
    draw_number(PX, 78, digits, 1, RLCD_INK);
    if (gain.on) {
        /* "+N" beside the score, rising as it goes. */
        char plus[13] = "+";
        rlcd_itoa((int)gain.value, plus + 1);
        int rise = 12 * progress(gain.t, GAIN_MS) / 1024;
        int x = PX + number_width(digits, 1) + 5;
        if (x + number_width(plus, 2) <= W - 4) draw_number(x, 80 - rise, plus, 2, RLCD_INK);
    }
    text(PX, 110, rlcd_tr("最高", "Best"), RLCD_TEXT_BODY, RLCD_INK);
    rlcd_itoa((int)best, digits);
    draw_number(PX, 132, digits, 1, RLCD_INK);

    draw_button(BUTTON_NEW, NEW_X);
    draw_button(BUTTON_UNDO, UNDO_X);
}

/* ---- The game ---- */
static void finish_animations(void) {
    anim.on = 0;
    bump.on = 0;
}

static void start_bump(int dir) {
    bump.on = 1;
    bump.t = 0;
    bump.dir = dir;
}

static void new_game(void) {
    finish_animations();
    g_new(&board, (unsigned)rlcd_random(), (unsigned)rlcd_random());
    has_undo = won = over = 0;
    ask = ASK_NONE;
    gain.on = 0;
    anim.on = 1;
    anim.t = SLIDE_MS; /* nothing slides: the two tiles grow in */
    anim.move.slides = 0;
    anim.move.merged = 0;
    anim.spawned = 0;
    for (int i = 0; i < G_CELLS; ++i)
        if (board.cell[i]) anim.spawned |= 1u << i;
    unsaved = 1;
}

static void play(int dir) {
    finish_animations();
    g_board before = board;
    g_move move;
    if (over || !g_move_board(&board, dir, &move)) {
        start_bump(dir);
        return;
    }
    undo_board = before;
    has_undo = 1;
    int cell = g_spawn(&board, (unsigned)rlcd_random());
    anim.on = 1;
    anim.t = 0;
    anim.move = move;
    anim.spawned = cell >= 0 ? 1u << cell : 0;
    if (move.gained) {
        gain.on = 1;
        gain.t = 0;
        gain.value = move.gained;
    }
    if (board.score > best) best = board.score;
    if (!won && g_max_exp(&board) >= G_WIN_EXP) {
        won = 1;
        ask = ASK_WIN;
        ask_wait = 0;
    }
    unsaved = 1;
}

static void undo(void) {
    if (!has_undo) return;
    finish_animations();
    board = undo_board;
    has_undo = 0;
    over = 0;
    /* A question still waiting is about the move undone; so is a win it made. */
    ask = ASK_NONE;
    won = g_max_exp(&board) >= G_WIN_EXP;
    gain.on = 0;
    unsaved = 1;
}

static void press_new(void) {
    /* Nothing to lose: no question. */
    if (over || board.score == 0) {
        new_game();
        return;
    }
    rlcd_confirm(TAG_NEW, rlcd_tr("开始新游戏？", "Start a New Game?"),
                 rlcd_tr("这一局的进度将会丢失。", "This game will be lost."), rlcd_tr("新游戏", "New Game"), 1);
}

/* Puts the question the game waits to ask, once the board is still. */
static void ask_now(void) {
    if (ask == ASK_NONE || anim.on || ask_wait < ASK_AFTER_MS) return;
    int asked;
    if (ask == ASK_WIN) {
        asked = rlcd_menu(TAG_WIN, rlcd_tr("你拼出了 2048！", "You Made 2048!"),
                          rlcd_tr("继续游戏\n新游戏", "Keep Going\nNew Game"));
    } else {
        char message[96], digits[12];
        int n = 0;
        const char* parts[3] = {rlcd_tr("本局得分 ", "You scored "), rlcd_itoa((int)board.score, digits),
                                board.score >= best && board.score > 0 ? rlcd_tr("，新纪录！", ", a new best!")
                                                                      : rlcd_tr("。", ".")};
        for (int p = 0; p < 3; ++p)
            for (const char* c = parts[p]; *c && n < (int)sizeof message - 1; ++c) message[n++] = *c;
        message[n] = '\0';
        asked = rlcd_confirm(TAG_OVER, rlcd_tr("没有可走的了", "No More Moves"), message,
                             rlcd_tr("再来一局", "Play Again"), 0);
    }
    /* 0: another question is up; ask again next frame. */
    if (asked) ask = ASK_NONE;
}

/* ---- Saving ---- */
static void save(void) {
    if (!unsaved) return;
    struct saved s;
    memset(&s, 0, sizeof s);
    memcpy(s.magic, kMagic, sizeof kMagic);
    memcpy(s.cell, board.cell, G_CELLS);
    memcpy(s.undo_cell, undo_board.cell, G_CELLS);
    s.score = board.score;
    s.undo_score = undo_board.score;
    s.best = best;
    s.has_undo = (unsigned char)has_undo;
    s.won = (unsigned char)won;
    if (rlcd_save(&s, sizeof s) == 1) unsaved = unsaved_ms = 0;
}

static int load(void) {
    struct saved s;
    if (rlcd_load(&s, sizeof s) != (int)sizeof s) return 0;
    for (int i = 0; i < 4; ++i)
        if (s.magic[i] != kMagic[i]) return 0;
    for (int i = 0; i < G_CELLS; ++i)
        if (s.cell[i] > 17 || s.undo_cell[i] > 17) return 0; /* 2^17 is the most 16 cells reach */
    memcpy(board.cell, s.cell, G_CELLS);
    memcpy(undo_board.cell, s.undo_cell, G_CELLS);
    board.score = s.score;
    undo_board.score = s.undo_score;
    best = s.best;
    has_undo = s.has_undo != 0;
    won = s.won != 0;
    return 1;
}

/* ---- The system's calls ---- */
RLCD_EXPORT("rlcd_build") void rlcd_build(int screen) {
    (void)screen;
    static int loaded;
    if (!loaded) {
        loaded = 1;
        for (int set = 0; set < GLYPH_SETS; ++set)
            for (int g = 0; g < GLYPH_CHARS; ++g)
                set_sprite(set * GLYPH_CHARS + g, glyph_width[set][g], glyph_cap[set],
                           glyph_bits + glyph_offset[set][g]);
        for (int a = 0; a < ART_COUNT; ++a) set_sprite(SPRITE_ART + a, art[a].w, art[a].h, art_bits + art[a].offset);
        if (!load()) new_game();
    }
    /* The board is swiped near both edges the system pulls from. */
    rlcd_canvas(RLCD_CANVAS_GUARD_EXIT);
}

RLCD_EXPORT("rlcd_event") void rlcd_event(int screen, int id, int value) { (void)screen, (void)id, (void)value; }

RLCD_EXPORT("rlcd_visible") void rlcd_visible(int screen, int shown) {
    (void)screen;
    /* rlcd_save in a frame keeps one save in RLCD_FRAME_SAVE_INTERVAL_MS;
     * here there is no such limit, and the app may not see another frame. */
    if (!shown) save();
}

RLCD_EXPORT("rlcd_answer") void rlcd_answer(int tag, int choice) {
    if ((tag == TAG_NEW || tag == TAG_OVER || tag == TAG_WIN) && choice == 1) new_game();
}

RLCD_EXPORT("rlcd_frame") void rlcd_frame(int screen, int ms) {
    (void)screen;
    /* A late frame moves as a short one, so a slide is seen, not skipped. */
    if (ms > 50) ms = 50;
    if (anim.on && (anim.t += ms) >= SLIDE_MS + (POP_MS > GROW_MS ? POP_MS : GROW_MS)) anim.on = 0;
    if (bump.on && (bump.t += ms) >= BUMP_MS) bump.on = 0;
    if (gain.on && (gain.t += ms) >= GAIN_MS) gain.on = 0;
    if (!over && !anim.on && ask == ASK_NONE && !g_can_move(&board)) {
        over = 1;
        ask = ASK_OVER;
        ask_wait = 0;
    }
    if (ask != ASK_NONE && !anim.on) ask_wait += ms;
    if (anim.on || bump.on || gain.on || touch.down || ask != ASK_NONE) {
        still_ms = 0;
        frame_every(1);
    } else if (still_ms < IDLE_AFTER_MS && (still_ms += ms) >= IDLE_AFTER_MS) {
        frame_every(IDLE_BEATS);
    }
    /* A save waits for a still board, or SAVE_AFTER_MS: the system writes it
     * to flash, and on the board an erase holds up the whole UI, game and
     * system: frames of 25-97 ms beside saves, in 3 runs of 24 swipes, a jump
     * in a slide but unseen on a still board.
     * A frame keeps a save at most every RLCD_FRAME_SAVE_INTERVAL_MS: one
     * refused is tried again each frame until it is kept. */
    if (unsaved) unsaved_ms += ms;
    if (still_ms >= IDLE_AFTER_MS || unsaved_ms >= SAVE_AFTER_MS) save();

    frame_ns = 0;
    frame_calls = 0;
    draw_board();
    draw_column();
    ask_now();
}

static int button_at(int x, int y) {
    /* A target 52 px across round each 40 px button. */
    int dy = y - BUTTON_Y, dn = x - NEW_X, du = x - UNDO_X, reach = (BUTTON_R + 6) * (BUTTON_R + 6);
    if (dn * dn + dy * dy <= reach) return BUTTON_NEW;
    if (du * du + dy * dy <= reach) return BUTTON_UNDO;
    return BUTTON_NONE;
}

RLCD_EXPORT("rlcd_touch") void rlcd_touch(int screen, int phase, int x, int y) {
    (void)screen;
    if (phase == RLCD_TOUCH_DOWN) {
        touch.down = 1;
        touch.x = x;
        touch.y = y;
        touch.swiped = 0;
        touch.button = button_at(x, y);
        touch.inside = touch.button != BUTTON_NONE;
        return;
    }
    if (!touch.down) return;
    if (phase == RLCD_TOUCH_CANCEL) {
        touch.down = 0;
        touch.button = BUTTON_NONE;
        return;
    }
    int dx = x - touch.x, dy = y - touch.y;
    int ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy;
    if (touch.button != BUTTON_NONE) {
        touch.inside = button_at(x, y) == touch.button;
        if (phase == RLCD_TOUCH_UP) {
            if (touch.inside) touch.button == BUTTON_NEW ? press_new() : undo();
            touch.down = 0;
            touch.button = BUTTON_NONE;
        }
        return;
    }
    /* A swipe moves the tiles as soon as it is one: not on lifting. One move
     * a touch, along the axis it went further on. */
    if (!touch.swiped && (ax >= SWIPE_PX || ay >= SWIPE_PX)) {
        touch.swiped = 1;
        play(ax > ay ? (dx < 0 ? G_LEFT : G_RIGHT) : (dy < 0 ? G_UP : G_DOWN));
    }
    if (phase == RLCD_TOUCH_UP) touch.down = 0;
}
