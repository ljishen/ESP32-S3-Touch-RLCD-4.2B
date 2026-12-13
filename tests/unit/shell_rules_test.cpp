#include "sys/shell/rules.h"
#include "test.h"

using sys::shell::LockInputs;
using sys::shell::pillIndex;
using sys::shell::resolveDark;
using sys::shell::shouldAutoLock;

TEST(shell_pill_takes_turns) {
    CHECK_EQ(pillIndex(0, 123456), size_t{0});
    CHECK_EQ(pillIndex(1, 123456), size_t{0});
    CHECK_EQ(pillIndex(2, 0), size_t{0});
    CHECK_EQ(pillIndex(2, sys::shell::kPillRotateMs - 1), size_t{0});
    CHECK_EQ(pillIndex(2, sys::shell::kPillRotateMs), size_t{1});
    CHECK_EQ(pillIndex(2, 2 * sys::shell::kPillRotateMs), size_t{0});
    CHECK_EQ(pillIndex(3, 5 * sys::shell::kPillRotateMs), size_t{2});
}

TEST(shell_auto_lock) {
    LockInputs idle;
    idle.autoLockSeconds = 60;
    idle.idleMs = 60000;
    CHECK(shouldAutoLock(idle));

    LockInputs in = idle;
    in.idleMs = 59999;
    CHECK(!shouldAutoLock(in));
    in = idle;
    in.autoLockSeconds = 0;  // never
    in.idleMs = 0xFFFFFFFFu;
    CHECK(!shouldAutoLock(in));
    // What holds it off, each alone.
    for (bool LockInputs::*blocker : {&LockInputs::touching, &LockInputs::ringing, &LockInputs::assistant,
                                      &LockInputs::setup, &LockInputs::standby}) {
        in = idle;
        in.*blocker = true;
        CHECK(!shouldAutoLock(in));
    }
}

TEST(shell_dark_appearance) {
    // Light and dark are what they say, whatever the hour.
    CHECK(!resolveDark(0, true, false, 23));
    CHECK(resolveDark(1, true, true, 12));
    // Automatic follows the sun where there is a forecast...
    CHECK(resolveDark(2, true, false, 12));
    CHECK(!resolveDark(2, true, true, 23));
    // ...and the clock where there is none: dark from 19:00 to 07:00.
    CHECK(!resolveDark(2, false, false, 18));
    CHECK(resolveDark(2, false, true, 19));
    CHECK(resolveDark(2, false, true, 0));
    CHECK(resolveDark(2, false, true, 6));
    CHECK(!resolveDark(2, false, false, 7));
}

TEST(shell_assistant_app_name) {
    CHECK_EQ(sys::shell::assistantAppName("日历", "Calendar"), std::string("日历, Calendar"));
    // An installed app named only in English (its Chinese name falls back to it) is named once.
    CHECK_EQ(sys::shell::assistantAppName("Two", "Two"), std::string("Two"));
}
