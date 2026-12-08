// Tiny test helper for the firmware host tests (same style as tests/test_main.cpp).
#pragma once

#include <cstdio>
#include <functional>
#include <vector>

namespace fwtest {

inline int& failures() { static int f = 0; return f; }
inline int& checks() { static int c = 0; return c; }

struct Case { const char* name; std::function<void()> fn; };
inline std::vector<Case>& registry() { static std::vector<Case> r; return r; }
struct Register {
    Register(const char* n, std::function<void()> f) { registry().push_back({n, std::move(f)}); }
};

inline int runAll() {
    for (auto& c : registry()) {
        int before = failures();
        c.fn();
        std::printf("%s %s\n", failures() == before ? "  ok  " : "  FAIL", c.name);
    }
    std::printf("%d checks, %d failed\n", checks(), failures());
    return failures() == 0 ? 0 : 1;
}

}  // namespace fwtest

#define CHECK(cond)                                                            \
    do {                                                                       \
        ++fwtest::checks();                                                    \
        if (!(cond)) {                                                         \
            ++fwtest::failures();                                              \
            std::printf("    FAILED %s:%d: %s\n", __FILE__, __LINE__, #cond);  \
        }                                                                      \
    } while (0)

#define CHECK_NEAR(a, b, tol) CHECK(std::fabs((a) - (b)) <= (tol))

#define TEST(name)                                         \
    static void name();                                    \
    static fwtest::Register reg_##name(#name, name);       \
    static void name()

#define TEST_MAIN() int main() { return fwtest::runAll(); }
