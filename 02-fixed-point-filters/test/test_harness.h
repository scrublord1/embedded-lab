/**
 * @file test_harness.h
 * @brief Minimal single-header unit test harness (no external dependencies).
 *
 * Usage:
 * @code
 *   static void test_something(void) { TEST_ASSERT_EQ(2, 1 + 1); }
 *   int main(void) { RUN_TEST(test_something); return TEST_REPORT(); }
 * @endcode
 * A failing assertion prints file:line and aborts the current test only.
 */
#ifndef TEST_HARNESS_H
#define TEST_HARNESS_H

#include <stdio.h>

static int th_tests_run;
static int th_tests_failed;
static int th_current_failed;

/** @brief Fail the current test if @p cond is false. */
#define TEST_ASSERT(cond)                                                  \
    do {                                                                   \
        if (!(cond)) {                                                     \
            printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);       \
            th_current_failed = 1;                                         \
            return;                                                        \
        }                                                                  \
    } while (0)

/** @brief Fail the current test if two integer values differ. */
#define TEST_ASSERT_EQ(expected, actual)                                   \
    do {                                                                   \
        long long th_e = (long long)(expected);                            \
        long long th_a = (long long)(actual);                              \
        if (th_e != th_a) {                                                \
            printf("  FAIL %s:%d: %s == %s (expected %lld, got %lld)\n",   \
                   __FILE__, __LINE__, #expected, #actual, th_e, th_a);    \
            th_current_failed = 1;                                         \
            return;                                                        \
        }                                                                  \
    } while (0)

/** @brief Run one test function and record its result. */
#define RUN_TEST(fn)                                                       \
    do {                                                                   \
        th_current_failed = 0;                                             \
        th_tests_run++;                                                    \
        fn();                                                              \
        if (th_current_failed) {                                           \
            th_tests_failed++;                                             \
            printf("[FAIL] %s\n", #fn);                                    \
        } else {                                                           \
            printf("[ OK ] %s\n", #fn);                                    \
        }                                                                  \
    } while (0)

/** @brief Print a summary; evaluates to the process exit code. */
#define TEST_REPORT()                                                      \
    (printf("\n%d tests, %d failed\n", th_tests_run, th_tests_failed),     \
     (th_tests_failed == 0) ? 0 : 1)

#endif /* TEST_HARNESS_H */
