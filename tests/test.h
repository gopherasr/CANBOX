/* A deliberately tiny test harness; the project has no external dependencies. */
#ifndef TEST_H
#define TEST_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(condition)                                                        \
    do {                                                                        \
        if (!(condition)) {                                                     \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition);         \
            exit(1);                                                            \
        }                                                                       \
    } while (0)

#define CHECK_EQ(actual, expected)                                              \
    do {                                                                        \
        long long actual_value = (long long)(actual);                           \
        long long expected_value = (long long)(expected);                       \
        if (actual_value != expected_value) {                                   \
            printf("FAIL %s:%d: %s = %lld, expected %lld\n", __FILE__, __LINE__,\
                   #actual, actual_value, expected_value);                      \
            exit(1);                                                            \
        }                                                                       \
    } while (0)

#define CHECK_BYTES(actual, actual_len, ...)                                    \
    do {                                                                        \
        const unsigned char expected_bytes[] = { __VA_ARGS__ };                 \
        CHECK_EQ((actual_len), sizeof(expected_bytes));                         \
        CHECK(memcmp((actual), expected_bytes, sizeof(expected_bytes)) == 0);   \
    } while (0)

#define RUN(test_fn)                                                            \
    do {                                                                        \
        test_fn();                                                              \
        printf("  ok  %s\n", #test_fn);                                         \
        tests_run++;                                                            \
    } while (0)

extern int tests_run;

void run_can_timing_tests(void);
void run_hiworld_frame_tests(void);
void run_astra_h_tests(void);
void run_integration_tests(void);
void run_candump_tests(void);
void run_display_tests(void);

#endif /* TEST_H */
