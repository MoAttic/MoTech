#ifndef MOTECH_RETROACHIEVEMENTS_CHECK_H
#define MOTECH_RETROACHIEVEMENTS_CHECK_H

#include <stdio.h>

static int g_checks;
static int g_failures;

#define CHECK(cond)                                                                                \
    do {                                                                                           \
        g_checks++;                                                                                \
        if (!(cond)) {                                                                             \
            (void)fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond);         \
            g_failures++;                                                                          \
        }                                                                                          \
    } while (0)

/** Prints the totals and returns the exit code. */
static inline int finish(const char *name) {
    (void)printf("%s: %d checks, %d failed\n", name, g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}

#endif
