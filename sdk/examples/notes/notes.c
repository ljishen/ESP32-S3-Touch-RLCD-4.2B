/* Notes: the example of API level 2. The root lists short notes, kept with
 * rlcd_save; New Note asks for a text, a note's row offers Edit and Delete
 * (Delete asks first), and adding one shows a banner. Screen 1, About, is
 * the route "about" in manifest.json; while it is on display a timer counts
 * the seconds it has been open. */
#include "rlcd.h"

enum { SCREEN_ROOT = 0, SCREEN_ABOUT = 1 };
enum { ROW_NEW = 1, ROW_ABOUT = 2, ROW_NOTE = 100 };
/* rlcd_answer tags: what was asked, and of which note. */
enum { ASK_NEW = 1, ASK_MENU = 100, ASK_EDIT = 200, ASK_DELETE = 300 };

#define MAX_NOTES 16
#define MAX_TEXT 64

static char notes[MAX_NOTES][MAX_TEXT + 1];
static int count;
static int loaded;
static int seconds; /* About has been on display */

/* Saved as the count, then each note's length and bytes. */
static void save(void) {
    static unsigned char data[1 + MAX_NOTES * (1 + MAX_TEXT)];
    int at = 0;
    data[at++] = (unsigned char)count;
    for (int i = 0; i < count; ++i) {
        int len = rlcd_strlen(notes[i]);
        data[at++] = (unsigned char)len;
        memcpy(&data[at], notes[i], (unsigned long)len);
        at += len;
    }
    rlcd_save(data, at);
}

static void load(void) {
    static unsigned char data[1 + MAX_NOTES * (1 + MAX_TEXT)];
    loaded = 1;
    int size = rlcd_load(data, (int)sizeof data);
    if (size < 1 || size > (int)sizeof data) return;
    int at = 1;
    for (int i = 0; i < data[0] && i < MAX_NOTES && at < size; ++i) {
        int len = data[at++];
        if (len > MAX_TEXT || at + len > size) break;
        memcpy(notes[i], &data[at], (unsigned long)len);
        notes[i][len] = '\0';
        at += len;
        count = i + 1;
    }
}

RLCD_EXPORT("rlcd_build") void rlcd_build(int screen) {
    if (!loaded) load();
    if (screen == SCREEN_ABOUT) {
        rlcd_title(rlcd_tr("关于", "About"));
        rlcd_section("", rlcd_tr("这个应用用到接口级别 2 的每一项。", "This app uses everything API level 2 adds."));
        rlcd_row2(0, RLCD_ICON_INFO, rlcd_tr("便签", "Notes"), rlcd_tr("示例应用", "An example app"), "1.0.0",
                  RLCD_NONE);
        char digits[12];
        rlcd_row2(0, RLCD_ICON_CLOCK, rlcd_tr("已打开", "Open for"), "", rlcd_itoa(seconds, digits), RLCD_NONE);
        return;
    }
    char digits[12];
    rlcd_title(rlcd_tr("便签", "Notes"));
    rlcd_section("", count == 0 ? rlcd_tr("还没有便签。", "No notes yet.") : "");
    for (int i = 0; i < count; ++i) {
        rlcd_row2(ROW_NOTE + i, RLCD_ICON_INFO, notes[i], rlcd_itoa(i + 1, digits), "", RLCD_NONE);
    }
    rlcd_section("", "");
    if (count < MAX_NOTES) rlcd_row(ROW_NEW, rlcd_tr("新便签", "New Note"), "", RLCD_NONE);
    rlcd_row(ROW_ABOUT, rlcd_tr("关于", "About"), "", RLCD_CHEVRON);
}

RLCD_EXPORT("rlcd_event") void rlcd_event(int screen, int id, int value) {
    (void)screen, (void)value;
    if (id == ROW_NEW) rlcd_input(ASK_NEW, rlcd_tr("新便签", "New Note"), "", MAX_TEXT);
    if (id == ROW_ABOUT) rlcd_push(SCREEN_ABOUT);
    if (id >= ROW_NOTE && id < ROW_NOTE + count) {
        rlcd_menu(ASK_MENU + (id - ROW_NOTE), notes[id - ROW_NOTE],
                  rlcd_tr("编辑\n删除", "Edit\nDelete"));
    }
}

RLCD_EXPORT("rlcd_answer") void rlcd_answer(int tag, int choice) {
    if (tag == ASK_NEW && choice > 0 && count < MAX_NOTES) {
        notes[count][rlcd_answer_text(notes[count], MAX_TEXT)] = '\0';
        ++count;
        save();
        rlcd_banner(rlcd_tr("便签", "Notes"), rlcd_tr("已添加便签。", "Note added."));
        rlcd_reload();
        return;
    }
    int note = tag % 100;
    if (note >= count) return;
    if (tag >= ASK_MENU && tag < ASK_EDIT) {
        if (choice == 0) rlcd_input(ASK_EDIT + note, rlcd_tr("编辑", "Edit"), notes[note], MAX_TEXT);
        if (choice == 1) {
            rlcd_confirm(ASK_DELETE + note, rlcd_tr("删除这条便签？", "Delete this note?"), notes[note],
                         rlcd_tr("删除", "Delete"), 1);
        }
    } else if (tag >= ASK_EDIT && tag < ASK_DELETE && choice > 0) {
        notes[note][rlcd_answer_text(notes[note], MAX_TEXT)] = '\0';
        save();
        rlcd_reload();
    } else if (tag >= ASK_DELETE && choice == 1) {
        for (int i = note; i + 1 < count; ++i) memcpy(notes[i], notes[i + 1], sizeof notes[i]);
        --count;
        save();
        rlcd_reload();
    }
}

RLCD_EXPORT("rlcd_visible") void rlcd_visible(int screen, int shown) {
    if (screen != SCREEN_ABOUT) return;
    if (shown) seconds = 0;
    rlcd_set_timer(shown ? 1000 : 0);
}

RLCD_EXPORT("rlcd_timer") void rlcd_timer(void) {
    ++seconds;
    rlcd_reload();
    rlcd_set_timer(1000);
}
