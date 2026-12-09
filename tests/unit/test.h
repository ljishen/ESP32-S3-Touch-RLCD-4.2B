// Micro test framework: TEST(name) { ... } registers itself; CHECK and CHECK_EQ
// record a failure with file:line and let the test continue.
#pragma once

#include <cstdio>
#include <sstream>
#include <string>

namespace test {

struct Case {
    const char* name;
    void (*fn)();
    Case* next;
};

inline Case*& head() {
    static Case* h = nullptr;
    return h;
}
inline int& failures() {
    static int n = 0;
    return n;
}

struct Registrar {
    // The node lives in the registrar itself so registration needs no heap.
    Case node;
    Registrar(const char* name, void (*fn)()) : node{name, fn, nullptr} {
        Case** p = &head();
        while (*p) p = &(*p)->next;
        *p = &node;
    }
};

inline void fail(const char* file, int line, const std::string& what) {
    ++failures();
    std::printf("  %s:%d: %s\n", file, line, what.c_str());
}

template <typename A, typename B>
void checkEq(const A& a, const B& b, const char* ea, const char* eb, const char* file, int line) {
    if (a == b) return;
    std::ostringstream s;
    s << "CHECK_EQ(" << ea << ", " << eb << "): " << a << " != " << b;
    fail(file, line, s.str());
}

}  // namespace test

#define TEST(name)                                                     \
    static void test_##name();                                         \
    static test::Registrar registrar_##name(#name, test_##name);       \
    static void test_##name()

#define CHECK(cond)                                                      \
    do {                                                                 \
        if (!(cond)) test::fail(__FILE__, __LINE__, "CHECK(" #cond ")"); \
    } while (0)

#define CHECK_EQ(a, b) test::checkEq((a), (b), #a, #b, __FILE__, __LINE__)
