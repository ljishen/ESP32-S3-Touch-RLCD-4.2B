/* Code for which clang calls memset and memcpy: a zeroed array and a struct
 * copy. Links only with the helpers in rlcd.h. */
#include "rlcd.h"

struct State {
    char names[8][32];
    int counts[16];
};
static struct State state, saved;

RLCD_EXPORT("rlcd_build") void rlcd_build(int screen) {
    char digits[100] = {0};
    rlcd_title(rlcd_itoa(state.counts[screen & 15], digits));
}
RLCD_EXPORT("rlcd_event") void rlcd_event(int screen, int id, int value) {
    (void)value;
    if (id == 1) saved = state;
    if (id == 2) state = saved;
    state.counts[screen & 15] += 1;
}
