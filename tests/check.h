#ifndef MOTECH_TEST_CHECK_H
#define MOTECH_TEST_CHECK_H

#include <math.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

/*
 * Every unit test has a hard budget of 100 ms of CPU time. test_begin arms it,
 * test_finish checks it, and a runaway test is killed by the timer. Tests never
 * touch the disk or the network: they use the in memory seams (memfs.h).
 */
constexpr long TEST_BUDGET_US = 100000;

static int g_failures;
static long g_start_us;

#define CHECK(cond)                                                                                \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            (void)fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond);         \
            g_failures++;                                                                          \
        }                                                                                          \
    } while (0)

#define CHECK_EQ(a, b) CHECK((a) == (b))
#define CHECK_STR(a, b) CHECK(strcmp((a), (b)) == 0)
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

static inline long test_cpu_us(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &ts) != 0) {
        return 0;
    }
    return (long)ts.tv_sec * 1000000L + ts.tv_nsec / 1000L;
}

static inline void test_on_budget([[maybe_unused]] int sig) {
    static const char msg[] = "test budget of 100 ms exceeded\n";
    ssize_t written = write(STDERR_FILENO, msg, sizeof(msg) - 1);
    (void)written;
    _exit(3);
}

static inline void test_arm_timer(long microseconds) {
    struct itimerval timer = {{0, 0}, {0, (suseconds_t)microseconds}};
    if (setitimer(ITIMER_PROF, &timer, nullptr) != 0) {
        (void)fprintf(stderr, "cannot arm the test timer\n");
        exit(1);
    }
}

/* Call first in main. */
static inline void test_begin(void) {
    struct sigaction action;
    memset(&action, 0, sizeof(action));
    action.sa_handler = test_on_budget;
    if (sigemptyset(&action.sa_mask) != 0 || sigaction(SIGPROF, &action, nullptr) != 0) {
        (void)fprintf(stderr, "cannot install the test budget handler\n");
        exit(1);
    }
    test_arm_timer(TEST_BUDGET_US);
    g_start_us = test_cpu_us();
}

/* Call last in main, return its value. */
static inline int test_finish(void) {
    long used = test_cpu_us() - g_start_us;
    test_arm_timer(0);
    if (used > TEST_BUDGET_US) {
        (void)fprintf(stderr, "test used %ld us, the budget is %ld us\n", used, TEST_BUDGET_US);
        g_failures++;
    }
    if (g_failures) {
        (void)fprintf(stderr, "%d check(s) failed\n", g_failures);
        return 1;
    }
    return 0;
}

#endif
