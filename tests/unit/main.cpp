// Runs every registered test, or only those whose name contains argv[1].
#include <cstring>

#include "test.h"

int main(int argc, char** argv) {
    const char* filter = argc > 1 ? argv[1] : "";
    int run = 0, failed = 0;
    for (test::Case* c = test::head(); c; c = c->next) {
        if (!std::strstr(c->name, filter)) continue;
        int before = test::failures();
        c->fn();
        ++run;
        if (test::failures() != before) {
            ++failed;
            std::printf("FAIL %s\n", c->name);
        }
    }
    std::printf("%d tests, %d failed\n", run, failed);
    return failed ? 1 : 0;
}
