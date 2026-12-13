/* rlcd.h: the system interface of an installed app, for C compiled to
 * WebAssembly. Build with tools/build_wasm.sh; the device side, with the
 * limits it enforces, is main/wasm/runtime.h.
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
 * compile time that each of these five meets its floor.
 *
 *   RLCD_MIN_INSTRUCTIONS  instructions in one call of rlcd_build or
 *                          rlcd_event, as the device's interpreter (WAMR's
 *                          fast interpreter) counts them; a call into the
 *                          system counts as one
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
