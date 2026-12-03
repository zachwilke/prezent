#pragma once

// Minimal assertion helpers shared by the focused reliability test executables.
#include <iostream>

namespace prezent_test {
inline int g_failures = 0;
}

#define EXPECT_TRUE(cond)                                                                        \
    do {                                                                                         \
        if (!(cond)) {                                                                           \
            std::cerr << "[FAIL] " << __FILE__ << ":" << __LINE__ << " -> " << #cond << "\n";    \
            ++prezent_test::g_failures;                                                          \
        }                                                                                        \
    } while (0)

#define EXPECT_EQ(a, b)                                                                          \
    do {                                                                                         \
        if (!((a) == (b))) {                                                                     \
            std::cerr << "[FAIL] " << __FILE__ << ":" << __LINE__ << " -> " << #a << " == " << #b \
                      << "\n";                                                                   \
            ++prezent_test::g_failures;                                                          \
        }                                                                                        \
    } while (0)

#define PREZENT_TEST_MAIN_RESULT()                                                               \
    (prezent_test::g_failures > 0                                                                \
         ? (std::cerr << prezent_test::g_failures << " assertion(s) failed.\n", 1)               \
         : (std::cout << "OK\n", 0))
