// Shared helpers for the Phase 8.1 export tests (header-only, test-only).
#pragma once

#include <cstdio>
#include <functional>
#include <string>

namespace exptest {
inline int& failures() { static int f = 0; return f; }
inline int& checks() { static int c = 0; return c; }
}  // namespace exptest

#define CHECK(cond)                                                                      \
    do {                                                                                 \
        ++exptest::checks();                                                             \
        if (!(cond)) {                                                                   \
            ++exptest::failures();                                                       \
            std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond);                  \
        }                                                                                \
    } while (0)

#define CHECK_MSG(cond, msg)                                                             \
    do {                                                                                 \
        ++exptest::checks();                                                             \
        if (!(cond)) {                                                                   \
            ++exptest::failures();                                                       \
            std::printf("FAIL %s:%d  %s  [%s]\n", __FILE__, __LINE__, #cond, std::string(msg).c_str()); \
        }                                                                                \
    } while (0)

inline int finishTest(const char* name) {
    std::printf("%s: %d checks, %d failed\n", name, exptest::checks(), exptest::failures());
    return exptest::failures() ? 1 : 0;
}
