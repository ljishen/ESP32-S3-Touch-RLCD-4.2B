/* rlcd.h: the system interface of an installed app, for C compiled to
 * WebAssembly. Build with tools/build_wasm.sh; the device side, with the
 * limits it enforces, is main/wasm/runtime.h. What API level 2 adds is marked
 * "level 2", and level 3 (a canvas, for games, and the date and time)
 * "level 3": an app that uses them says "api": 2 or 3 in its manifest.json.
 *
 * An app defines two functions and the system calls them:
 *
 *   RLCD_EXPORT("rlcd_build") void rlcd_build(int screen)
 *       Describe `screen` (0 is the root): rlcd_title, then rlcd_section and
 *       rlcd_row. Called whenever the screen is shown or redrawn.
 *   RLCD_EXPORT("rlcd_event") void rlcd_event(int screen, int id, int value)
 *       The user tapped row `id` (value 0) or set its switch (value 0 or 1).
 *       Change state here, then call rlcd_reload, rlcd_push or rlcd_pop.
 *
 * Text is UTF-8, at most RLCD_MIN_TEXT_BYTES a string. A row with id 0 shows
 * text only. There is no libc: the helpers below are all there is, with
 * memset, memcpy and memmove, which the compiler calls for zeroed arrays and
 * struct copies.
 */
#ifndef RLCD_GUARANTEES_H
#define RLCD_GUARANTEES_H

/* Five limits an app at API level 1 (the "api" in its manifest.json) may
 * count on. Each is a floor: every firmware that runs level-1 apps gives at
 * least this much. Within a level the numbers only go up: a later firmware
 * may raise one, never lower it, and a later level keeps these for level-1
 * apps. An app that counts on more than a floor may be stopped on another
 * firmware. Other limits (module size, stack, screen depth) have no floor
 * yet. The device's own limits are in main/wasm/runtime.h, which checks at
 * compile time that each limit meets its floor here.
 *
 *   RLCD_MIN_INSTRUCTIONS  instructions in one call of an export the system
 *                          calls (rlcd_build, rlcd_event, and from level 2
 *                          rlcd_answer, rlcd_timer and rlcd_visible), as the
 *                          device's interpreter (WAMR's
 *                          fast interpreter) counts them; a call into the
 *                          system counts as one (but not the rlcd_build an
 *                          rlcd_reload in a level-3 rlcd_frame or rlcd_touch
 *                          asks for: RLCD_MIN_FRAME_INSTRUCTIONS)
 *   RLCD_MIN_MEMORY_PAGES  64 KiB pages of linear memory the module may declare
 *   RLCD_MIN_ROWS          rows on one screen, across its sections
 *   RLCD_MIN_SECTIONS      sections on one screen
 *   RLCD_MIN_TEXT_BYTES    bytes of UTF-8 in one title, value, header or footer
 */
#define RLCD_MIN_INSTRUCTIONS 250000
#define RLCD_MIN_MEMORY_PAGES 4
#define RLCD_MIN_ROWS 64
#define RLCD_MIN_SECTIONS 16
#define RLCD_MIN_TEXT_BYTES 256

/* Level 2 adds three, on the same terms:
 *
 *   RLCD_MIN_SAVE_BYTES    bytes of saved data (rlcd_save)
 *   RLCD_MIN_STORAGE_CALLS calls of rlcd_save and rlcd_load together in one call
 *   RLCD_MIN_MENU_OPTIONS  options in one menu (rlcd_menu)
 */
#define RLCD_MIN_SAVE_BYTES 8192
#define RLCD_MIN_STORAGE_CALLS 64
#define RLCD_MIN_MENU_OPTIONS 4

/* Level 2's fixed rules: the shortest timer, the time between two banners,
 * and the routes a manifest may name (core::kMaxAppRoutes). */
#define RLCD_TIMER_MIN_MS 1000
#define RLCD_BANNER_INTERVAL_MS 10000
#define RLCD_MAX_ROUTES 8

/* Level 3 adds six, on the same terms, all but the last for games:
 *
 *   RLCD_MIN_FRAME_INSTRUCTIONS  instructions in one call of rlcd_frame or
 *                                rlcd_touch, or of the rlcd_build that an
 *                                rlcd_reload in them asks for
 *   RLCD_MIN_DRAW_CALLS          drawing calls in one rlcd_frame
 *   RLCD_MIN_FRAME_DRAW_US       the system's drawing of one rlcd_frame, in
 *                                microseconds as RLCD_DRAW_NS_* count it
 *   RLCD_MIN_SPRITES             sprites, ids 0 to RLCD_MIN_SPRITES - 1
 *   RLCD_MIN_SPRITE_SIZE         pixels of a sprite's width and of its height
 *   RLCD_MIN_ZONE_CALLS          calls of rlcd_utc_offset and rlcd_local_date
 *                                together in one call
 */
#define RLCD_MIN_FRAME_INSTRUCTIONS 100000
#define RLCD_MIN_DRAW_CALLS 512
#define RLCD_MIN_FRAME_DRAW_US 20000
#define RLCD_MIN_SPRITES 64
#define RLCD_MIN_SPRITE_SIZE 128
#define RLCD_MIN_ZONE_CALLS 128

/* Level 3's fixed rules: the canvas covers the whole screen, frames come on
 * the system's beat of RLCD_FRAME_MS (or every 1 to RLCD_MAX_FRAME_BEATS beats,
 * rlcd_frame_every), a disc or ring is at most RLCD_MAX_RADIUS, and rlcd_save
 * in rlcd_frame or rlcd_touch, or in the rlcd_build that an rlcd_reload in
 * them asks for, keeps one save at most every RLCD_FRAME_SAVE_INTERVAL_MS (it
 * returns 0 for the others). */
#define RLCD_CANVAS_WIDTH 400
#define RLCD_CANVAS_HEIGHT 300
#define RLCD_FRAME_MS 31
#define RLCD_FRAME_SAVE_INTERVAL_MS 5000
#define RLCD_MAX_FRAME_BEATS 32
#define RLCD_MAX_RADIUS 4096

/* What the system counts for drawing a call, measured on the device (each
 * rounded up): one call, then for each row of the canvas from the call's top
 * to its bottom, whatever its columns (none for an empty fill or frame_rect),
 * by kind; text by the byte; a sprite by the row and by the pixel of its width
 * on each of those rows. */
#define RLCD_DRAW_NS_CALL 5000
#define RLCD_DRAW_NS_FILL_ROW 600 /* fill and frame_rect */
#define RLCD_DRAW_NS_LINE_ROW 3400
#define RLCD_DRAW_NS_DISC_ROW 1900
#define RLCD_DRAW_NS_RING_ROW 3000
#define RLCD_DRAW_NS_TEXT_BYTE 12000
#define RLCD_DRAW_NS_SPRITE_ROW 600
#define RLCD_DRAW_NS_SPRITE_PIXEL 40

#endif

/* The firmware includes this file for the floors above only. */
#if !defined(RLCD_H) && !defined(RLCD_GUARANTEES_ONLY)
#define RLCD_H

#define RLCD_IMPORT(module, name) __attribute__((import_module(module), import_name(name)))
#define RLCD_EXPORT(name) __attribute__((export_name(name)))

/* Called by the compiler, not only by name. Weak, so a file of the app's own
 * may define them instead; no_builtin keeps clang from turning their loops
 * into calls to themselves. */
__attribute__((weak, no_builtin("memset"))) void* memset(void* dest, int c, unsigned long n) {
    unsigned char* d = (unsigned char*)dest;
    while (n-- > 0) *d++ = (unsigned char)c;
    return dest;
}
__attribute__((weak, no_builtin("memmove"))) void* memmove(void* dest, const void* src, unsigned long n) {
    unsigned char* d = (unsigned char*)dest;
    const unsigned char* s = (const unsigned char*)src;
    if (d < s) {
        while (n-- > 0) *d++ = *s++;
    } else {
        while (n-- > 0) d[n] = s[n];
    }
    return dest;
}
__attribute__((weak, no_builtin("memcpy"))) void* memcpy(void* dest, const void* src, unsigned long n) {
    return memmove(dest, src, n);
}

/* What a row shows at its trailing end. */
enum {
    RLCD_NONE = 0,
    RLCD_CHEVRON = 1,     /* leads to another screen */
    RLCD_SWITCH_OFF = 2,  /* a switch; the row reports its changes, not taps */
    RLCD_SWITCH_ON = 3,
    RLCD_CHECKMARK = 4,
};

/* rlcd_ui_v1: the screen being described (inside rlcd_build only). */
RLCD_IMPORT("rlcd_ui_v1", "title") void rlcd_title_n(const char* text, int len);
RLCD_IMPORT("rlcd_ui_v1", "section")
void rlcd_section_n(const char* header, int header_len, const char* footer, int footer_len);
RLCD_IMPORT("rlcd_ui_v1", "row")
void rlcd_row_n(int id, const char* title, int title_len, const char* value, int value_len, int accessory);

/* rlcd_ui_v1: navigation (inside rlcd_event only), done after it returns. */
RLCD_IMPORT("rlcd_ui_v1", "push") void rlcd_push(int screen);
RLCD_IMPORT("rlcd_ui_v1", "pop") void rlcd_pop(void);
RLCD_IMPORT("rlcd_ui_v1", "reload") void rlcd_reload(void);

/* rlcd_sys_v1 */
RLCD_IMPORT("rlcd_sys_v1", "language") int rlcd_language(void); /* 0 Chinese, 1 English */
RLCD_IMPORT("rlcd_sys_v1", "log") void rlcd_log_n(const char* text, int len);

/* Level 2. Icons for rlcd_row2, from the system's 20 px set. */
enum {
    RLCD_ICON_NONE = 0,
    RLCD_ICON_INFO = 1,
    RLCD_ICON_WARNING = 2,
    RLCD_ICON_GEAR = 3,
    RLCD_ICON_CLOCK = 4,
    RLCD_ICON_ALARM = 5,
    RLCD_ICON_TIMER = 6,
    RLCD_ICON_MUSIC = 7,
    RLCD_ICON_SUN = 8,
    RLCD_ICON_MOON = 9,
    RLCD_ICON_CLOUD = 10,
    RLCD_ICON_DROP = 11,
    RLCD_ICON_THERMOMETER = 12,
    RLCD_ICON_WIFI = 13,
    RLCD_ICON_MIC = 14,
    RLCD_ICON_DOWNLOAD = 15,
    RLCD_ICON_BATTERY = 16,
};

/* Level 2, rlcd_ui_v2: a row with an icon and a second line (inside rlcd_build). */
RLCD_IMPORT("rlcd_ui_v2", "row2")
void rlcd_row2_n(int id, int icon, const char* title, int title_len, const char* subtitle, int subtitle_len,
                 const char* value, int value_len, int accessory);

/* Level 2, rlcd_ui_v2: questions. Outside rlcd_build and rlcd_visible; the
 * question is put once the call returns, and the answer comes later as
 *
 *   RLCD_EXPORT("rlcd_answer") void rlcd_answer(int tag, int choice)
 *
 * with the tag given here: for a confirmation 1 (the button) or 0 (Cancel);
 * for a menu the option, counted from 0, or -1; for an input the text's length
 * in bytes, or -1 for Cancel, and rlcd_answer_text copies the text (only
 * inside rlcd_answer). One question at a time: each returns 0, and asks
 * nothing, while another waits for its answer. An app that imports one of
 * them must export rlcd_answer. The answer can also be Cancel when the user
 * leaves the app: rlcd_answer then runs while the app is away, where it
 * cannot navigate (rlcd_push and rlcd_pop are ignored), and a question it
 * asks is put when the app is back. */
RLCD_IMPORT("rlcd_ui_v2", "confirm")
int rlcd_confirm_n(int tag, const char* title, int title_len, const char* message, int message_len,
                   const char* ok, int ok_len, int destructive);
/* options: 1 to RLCD_MIN_MENU_OPTIONS texts separated by '\n', none empty. */
RLCD_IMPORT("rlcd_ui_v2", "menu")
int rlcd_menu_n(int tag, const char* title, int title_len, const char* options, int options_len);
/* A keyboard for a text of at most max_bytes (1 to RLCD_MIN_TEXT_BYTES), starting with `text`. */
RLCD_IMPORT("rlcd_ui_v2", "input")
int rlcd_input_n(int tag, const char* title, int title_len, const char* text, int text_len, int max_bytes);
RLCD_IMPORT("rlcd_ui_v2", "answer_text") int rlcd_answer_text(char* out, int capacity);

/* Level 2, rlcd_sys_v2. Saved data is one block of at most
 * RLCD_MIN_SAVE_BYTES, replaced whole by each save (1 when taken; 0 when too
 * large or the device's storage is full, and the last save stays) and kept on
 * the device while the app is installed. rlcd_load copies at most `capacity`
 * bytes and returns the size saved, or -1 when nothing is.
 * Save once when something changed: an app that saves and loads more than
 * RLCD_MIN_STORAGE_CALLS times in one call may be stopped. */
RLCD_IMPORT("rlcd_sys_v2", "save") int rlcd_save(const void* data, int len);
RLCD_IMPORT("rlcd_sys_v2", "load") int rlcd_load(void* out, int capacity);
/* Calls
 *
 *   RLCD_EXPORT("rlcd_timer") void rlcd_timer(void)
 *
 * once after `ms` (at least RLCD_TIMER_MIN_MS; less is taken as that), and only while one
 * of the app's screens is on display: a timer due while the app is away
 * comes when it is back, and one due while its screens slide comes when they
 * stop. A new call replaces the timer; 0 cancels it. An app
 * that imports it must export rlcd_timer. */
RLCD_IMPORT("rlcd_sys_v2", "timer") void rlcd_set_timer(int ms);
/* A banner over whatever is on screen: the app's name and the title on its
 * first line (the name alone without a title), the message on its second. 0,
 * and none shown, within RLCD_BANNER_INTERVAL_MS of the last. */
RLCD_IMPORT("rlcd_sys_v2", "banner")
int rlcd_banner_n(const char* title, int title_len, const char* message, int message_len);

/* Level 2, optional export: screen `screen` came on display (shown 1) or
 * left it (0), also when the whole app goes to the background and back.
 * It may call rlcd_reload, but not navigate or ask.
 *
 *   RLCD_EXPORT("rlcd_visible") void rlcd_visible(int screen, int shown)
 *
 * And in manifest.json, "routes": {"name": screen, ...} names up to RLCD_MAX_ROUTES screens
 * the assistant can open: the system pushes that screen over the root. */

/* Level 3, rlcd_ui_v3: a canvas (games).
 *
 * In rlcd_build, rlcd_canvas makes the screen a canvas of RLCD_CANVAS_WIDTH x
 * RLCD_CANVAS_HEIGHT pixels, the whole screen: the status bar goes, and the
 * system draws only the home indicator over it. Title, sections and rows are
 * not drawn on a canvas. While the canvas is on display the system calls
 *
 *   RLCD_EXPORT("rlcd_frame") void rlcd_frame(int screen, int ms)
 *
 * once a frame, `ms` the time since the last call (0 for the first after the
 * screen came on display). The app draws the whole frame each time, with the
 * calls below, only inside rlcd_frame: the system keeps them in a list and
 * draws them once the call returns, in order, onto a canvas cleared to paper.
 * Coordinates are pixels from the top-left; what falls outside is clipped. A
 * disc or ring of radius over RLCD_MAX_RADIUS stops the app. A module that imports
 * rlcd_canvas must export rlcd_frame. The touches come as
 *
 *   RLCD_EXPORT("rlcd_touch") void rlcd_touch(int screen, int phase, int x, int y)
 *
 * (optional) before the next frame, phase one of RLCD_TOUCH_*: of the moves
 * since the last frame only the last comes. A touch that begins while the
 * canvas is covered or sliding does not come at all; one the canvas loses
 * that way ends with RLCD_TOUCH_CANCEL before the next frame or touch it
 * gets. A pull up from the bottom edge (Home), in from the left (Back) or
 * down from the top-right corner (Control Center) is the system's.
 * rlcd_frame and rlcd_touch may navigate and ask questions as rlcd_event does.
 * An rlcd_reload in them calls rlcd_build in place of the next frame, on a
 * frame's terms: the drawing stays, and the frame after counts both beats.
 * The screen locks after the auto-lock time without a touch, as in any app.
 * With RLCD_CANVAS_GUARD_EXIT in `flags` the first pull from the bottom edge,
 * or from the left where there is a screen to go back to, only shows a hint
 * to pull again, and a second from the same edge while the hint shows goes
 * through: a game played near the edges is not left by accident. */
enum { RLCD_CANVAS_GUARD_EXIT = 1 };
enum { RLCD_TOUCH_DOWN = 0, RLCD_TOUCH_MOVE = 1, RLCD_TOUCH_UP = 2, RLCD_TOUCH_CANCEL = 3 };
enum { RLCD_PAPER = 0, RLCD_INK = 1 };                                  /* colours */
/* 12, 16 and 20 px. RLCD_TEXT_SMALL has only the Chinese characters the
 * system's own text uses; BODY and TITLE have all of GB 2312's
 * Chinese characters. */
enum { RLCD_TEXT_SMALL = 0, RLCD_TEXT_BODY = 1, RLCD_TEXT_TITLE = 2 };
RLCD_IMPORT("rlcd_ui_v3", "canvas") void rlcd_canvas(int flags);
/* Frames every `beats` beats of RLCD_FRAME_MS, 1 to RLCD_MAX_FRAME_BEATS
 * (default 1): a slow game draws fewer and spends less battery. */
RLCD_IMPORT("rlcd_ui_v3", "frame_every") void rlcd_frame_every(int beats);
RLCD_IMPORT("rlcd_ui_v3", "fill") void rlcd_fill(int x, int y, int w, int h, int color);
RLCD_IMPORT("rlcd_ui_v3", "frame_rect") void rlcd_frame_rect(int x, int y, int w, int h, int color);
RLCD_IMPORT("rlcd_ui_v3", "line") void rlcd_line(int x0, int y0, int x1, int y1, int color);
RLCD_IMPORT("rlcd_ui_v3", "disc") void rlcd_disc(int cx, int cy, int r, int color);
RLCD_IMPORT("rlcd_ui_v3", "ring") void rlcd_ring(int cx, int cy, int r, int color);
/* (x, y) is the top-left of the line; RLCD_MIN_TEXT_BYTES at most. */
RLCD_IMPORT("rlcd_ui_v3", "text") void rlcd_text_n(int x, int y, const char* text, int len, int size, int color);
/* A sprite is a 1-bit picture the system keeps, set once and drawn by its id
 * as often as needed. `bits` are its rows from the top, each (w + 7) / 8 bytes,
 * the leftmost pixel in the top bit, 1 where it is drawn (a PBM's raster); `len`
 * must be (w + 7) / 8 * h. Setting an id again replaces it. It may be set in
 * any call; rlcd_sprite draws it, in rlcd_frame, with its top-left at (x, y):
 * the 1 bits in `color`, the 0 bits leave what is under them. Like the other
 * calls it is drawn after rlcd_frame returns, so a sprite drawn in a frame may
 * not be set again in that frame: that stops the app. Set again in another
 * call, it shows as it is now where the last frame drew it, unless it is wider
 * or taller than then: that one is left out until the next frame draws it. */
RLCD_IMPORT("rlcd_ui_v3", "sprite_set") void rlcd_sprite_set_n(int id, int w, int h, const void* bits, int len);
RLCD_IMPORT("rlcd_ui_v3", "sprite") void rlcd_sprite(int id, int x, int y, int color);

/* Level 3, rlcd_sys_v3: milliseconds since the device started (wraps after
 * about 24 days), and 32 random bits. */
RLCD_IMPORT("rlcd_sys_v3", "millis") int rlcd_millis(void);
RLCD_IMPORT("rlcd_sys_v3", "random") int rlcd_random(void);
/* Level 3, rlcd_sys_v3, also for apps without a canvas. The time: seconds since
 * 1970-01-01 in UTC, 0 while the device's clock is not set. It can jump, either
 * way, when the clock is set: count durations with rlcd_millis. The user's time
 * zone: how many seconds its local time is ahead of UTC at the moment `time`,
 * daylight time included, for times from 1970 to 9999. An app that asks more
 * than RLCD_MIN_ZONE_CALLS times in one call may be stopped. */
RLCD_IMPORT("rlcd_sys_v3", "time") long long rlcd_time(void);
RLCD_IMPORT("rlcd_sys_v3", "utc_offset") int rlcd_utc_offset(long long time);

typedef struct {
    int year, month, day; /* month and day from 1 */
    int weekday;          /* 0 is Sunday */
    int hour, minute, second;
} rlcd_date;

/* The date and time of day in the user's time zone at `time`, as rlcd_time
 * gives it, from 1970 to 9999: an earlier or later one gives wrong fields. A
 * year starts in March here, so the leap day is its last. */
static inline rlcd_date rlcd_local_date(long long time) {
    rlcd_date d;
    long long local = time + rlcd_utc_offset(time);
    int days = (int)(local / 86400), rest = (int)(local % 86400);
    if (rest < 0) --days, rest += 86400; /* west of UTC on 1970-01-01 */
    d.hour = rest / 3600;
    d.minute = rest / 60 % 60;
    d.second = rest % 60;
    d.weekday = (days + 11) % 7; /* 1970-01-01 was a Thursday */
    int z = days + 719468; /* since 0000-03-01 */
    int in_era = z % 146097;
    int year = (in_era - in_era / 1460 + in_era / 36524 - in_era / 146096) / 365;
    int in_year = in_era - (365 * year + year / 4 - year / 100);
    int month = (5 * in_year + 2) / 153;
    d.day = in_year - (153 * month + 2) / 5 + 1;
    d.month = month < 10 ? month + 3 : month - 9;
    d.year = z / 146097 * 400 + year + (d.month <= 2 ? 1 : 0);
    return d;
}

static inline int rlcd_strlen(const char* s) {
    int n = 0;
    while (s[n] != '\0') ++n;
    return n;
}

/* The same calls with NUL-terminated strings. */
static inline void rlcd_title(const char* text) { rlcd_title_n(text, rlcd_strlen(text)); }
static inline void rlcd_section(const char* header, const char* footer) {
    rlcd_section_n(header, rlcd_strlen(header), footer, rlcd_strlen(footer));
}
static inline void rlcd_row(int id, const char* title, const char* value, int accessory) {
    rlcd_row_n(id, title, rlcd_strlen(title), value, rlcd_strlen(value), accessory);
}
static inline void rlcd_log(const char* text) { rlcd_log_n(text, rlcd_strlen(text)); }
static inline void rlcd_row2(int id, int icon, const char* title, const char* subtitle, const char* value,
                             int accessory) {
    rlcd_row2_n(id, icon, title, rlcd_strlen(title), subtitle, rlcd_strlen(subtitle), value, rlcd_strlen(value),
                accessory);
}
static inline int rlcd_confirm(int tag, const char* title, const char* message, const char* ok, int destructive) {
    return rlcd_confirm_n(tag, title, rlcd_strlen(title), message, rlcd_strlen(message), ok, rlcd_strlen(ok),
                          destructive);
}
static inline int rlcd_menu(int tag, const char* title, const char* options) {
    return rlcd_menu_n(tag, title, rlcd_strlen(title), options, rlcd_strlen(options));
}
static inline int rlcd_input(int tag, const char* title, const char* text, int max_bytes) {
    return rlcd_input_n(tag, title, rlcd_strlen(title), text, rlcd_strlen(text), max_bytes);
}
static inline int rlcd_banner(const char* title, const char* message) {
    return rlcd_banner_n(title, rlcd_strlen(title), message, rlcd_strlen(message));
}
static inline void rlcd_text(int x, int y, const char* text, int size, int color) {
    rlcd_text_n(x, y, text, rlcd_strlen(text), size, color);
}
static inline void rlcd_sprite_set(int id, int w, int h, const void* bits) {
    rlcd_sprite_set_n(id, w, h, bits, (w + 7) / 8 * h);
}

/* Chinese or English by the system language. The language can change while
 * the app runs: the app keeps its state and rlcd_build is called again for
 * each screen, so choose text in rlcd_build, not in rlcd_event or ahead. */
static inline const char* rlcd_tr(const char* zh, const char* en) { return rlcd_language() == 1 ? en : zh; }

/* Writes n in decimal and a NUL into out (12 bytes is enough); returns out. */
static inline char* rlcd_itoa(int n, char* out) {
    char digits[11];
    int count = 0, at = 0;
    unsigned u = n < 0 ? 0u - (unsigned)n : (unsigned)n;
    do {
        digits[count++] = (char)('0' + u % 10);
        u /= 10;
    } while (u != 0);
    if (n < 0) out[at++] = '-';
    while (count > 0) out[at++] = digits[--count];
    out[at] = '\0';
    return out;
}

#endif
