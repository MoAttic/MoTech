#ifndef MOTECH_TEST_CHECK_H
#define MOTECH_TEST_CHECK_H

#include <inttypes.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "test_host.h"

/*
 * Every unit test has a hard budget of 100 ms of CPU time. test_begin arms it,
 * test_finish checks it, and the system ends a runaway test. Tests never
 * touch the disk or the network: they use the in memory seams (memfs.h).
 */
constexpr int64_t TEST_BUDGET_US = 100000;

/* True for two equal strings. A null string equals none, so it fails a check and stops nothing. */
static inline bool test_same_text(const char *a, const char *b) {
    return a != nullptr && b != nullptr && strcmp(a, b) == 0;
}

static int g_failures;
static int64_t g_start_us;

#define CHECK(cond)                                                                                \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            (void)fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond);         \
            g_failures++;                                                                          \
        }                                                                                          \
    } while (0)

#define CHECK_EQ(a, b) CHECK((a) == (b))
#define CHECK_STR(a, b) CHECK(test_same_text((a), (b)))
#define CHECK_NEAR(a, b, eps) CHECK(fabs((double)(a) - (double)(b)) <= (eps))

/* Appends `text` to the NUL terminated buffer `dst` of `cap` bytes, cutting what does not fit. */
static inline void test_append(char *dst, size_t cap, const char *text) {
    size_t used = strlen(dst);
    size_t room = cap > used ? cap - used - 1 : 0;
    size_t n = strlen(text);
    n = n < room ? n : room;
    if (cap > used) {
        memcpy(dst + used, text, n);
        dst[used + n] = 0;
    }
}

/* Call first in main. */
static inline void test_begin(void) {
    test_host_limit_cpu(TEST_BUDGET_US);
    g_start_us = test_host_cpu_us();
}

/* Call last in main, return its value. */
static inline int test_finish(void) {
    int64_t used = test_host_cpu_us() - g_start_us;
    test_host_limit_cpu(0);
    if (used > TEST_BUDGET_US) {
        (void)fprintf(stderr, "test used %" PRId64 " us, the budget is %" PRId64 " us\n", used,
                      TEST_BUDGET_US);
        g_failures++;
    }
    if (g_failures) {
        (void)fprintf(stderr, "%d check(s) failed\n", g_failures);
        return 1;
    }
    return 0;
}

#endif
