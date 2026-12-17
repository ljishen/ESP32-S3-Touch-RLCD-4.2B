/* Level 3 without a canvas: a row for the time now and for some moments,
 * titled by the moment and showing it in the user's time zone, and the zone's
 * offset at a time no calendar holds. An event asks for it `value` times. */
#include "rlcd.h"

static char text[64];
static int length;

static void number(int n, int digits) {
    char s[12];
    int count = rlcd_strlen(rlcd_itoa(n, s));
    while (count < digits--) text[length++] = '0';
    for (int i = 0; i < count; ++i) text[length++] = s[i];
}

static void row(const char* title, long long time) {
    rlcd_date d = rlcd_local_date(time);
    length = 0;
    number(d.year, 4), text[length++] = '-', number(d.month, 2), text[length++] = '-', number(d.day, 2);
    text[length++] = ' ', number(d.weekday, 1), text[length++] = ' ';
    number(d.hour, 2), text[length++] = ':', number(d.minute, 2), text[length++] = ':', number(d.second, 2);
    text[length++] = ' ', number(rlcd_utc_offset(time), 1);
    rlcd_row_n(0, title, rlcd_strlen(title), text, length, RLCD_NONE);
}

RLCD_EXPORT("rlcd_build") void rlcd_build(int screen) {
    (void)screen;
    rlcd_title("Clock");
    rlcd_section("", "");
    row(rlcd_time() == 0 ? "unset" : "now", rlcd_time());
    row("epoch", 0);
    row("winter", 1796688000);
    row("summer", 1783512000);
    row("leap day", 951782400);
    row("last", 253402300799);
    char offset[12];
    rlcd_row(0, "never", rlcd_itoa(rlcd_utc_offset(0x7fffffffffffffff), offset), RLCD_NONE);
}
RLCD_EXPORT("rlcd_event") void rlcd_event(int screen, int id, int value) {
    (void)screen, (void)id;
    for (int i = 0; i < value; ++i) rlcd_utc_offset(0);
}
