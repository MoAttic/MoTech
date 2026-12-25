#ifndef MOTECH_TEST_PARAM_H
#define MOTECH_TEST_PARAM_H

#include <stddef.h>

/*
 * A parameterized sweep over window sizes, clock rates or their cross product. The tables belong to
 * the caller and may be built at run time. The harness holds no size and no rate of its own,
 * allocates nothing and runs the cases in table order. A project that fetches MoTech links the
 * motech_testing target to use it.
 */

/* One surface size in pixels. */
typedef struct MoTechParamSize {
    int width;
    int height;
} MoTechParamSize;

/* One case of a sweep. The values of an axis that the sweep does not run over are zero. */
typedef struct MoTechParamCase {
    size_t index;
    int width;
    int height;
    int hz;
} MoTechParamCase;

/* The axes of a sweep. An absent axis is a null table with a count of zero. */
typedef struct MoTechParamTable {
    const MoTechParamSize *sizes;
    size_t size_count;
    const int *rates; /* whole ticks or frames per second */
    size_t rate_count;
} MoTechParamTable;

/* Judges one case and returns true when it passed. */
typedef bool (*MoTechParamCheck)(const MoTechParamCase *item, void *user);

/* Hears about one case that failed. */
typedef void (*MoTechParamFail)(const MoTechParamCase *item, void *user);

/* What a sweep calls. Both functions are required and get the same user pointer. */
typedef struct MoTechParamRun {
    MoTechParamCheck check;
    MoTechParamFail fail;
    void *user;
} MoTechParamRun;

/* What a sweep did. A refused sweep ran no case at all. */
typedef struct MoTechParamResult {
    size_t cases;
    size_t failed;
    bool refused;
} MoTechParamResult;

/*
 * Runs every case, going on after a failure so that each failing case is heard. Sizes vary slowest.
 * The whole call is refused before the first case when an argument or a function is missing, when
 * both axes are absent, when a table and its count disagree, or when any value is not positive.
 */
[[nodiscard]] MoTechParamResult motech_param_run(const MoTechParamTable *table,
                                                 const MoTechParamRun *run);

/* True when the sweep was accepted, ran at least one case and none failed. */
bool motech_param_ok(MoTechParamResult result);

/* A fail function that prints the case to standard error. It ignores the user pointer. */
void motech_param_print(const MoTechParamCase *item, void *user);

#endif
