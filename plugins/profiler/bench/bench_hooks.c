#include "motech_profiler.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/*
 * What the hooks cost for each call, by the clock of the system. It times the same small function
 * with the hooks and without them, a zone and a mutex that nobody holds, each without a run and
 * inside one. The fastest of some rounds counts, since the system only ever adds time. The argument
 * is a folder to work in. It prints a table and judges nothing, so a busy machine fails no build.
 */

static_assert(MOTECH_PROFILE == 1, "a build without the seam has no hook to time");

constexpr unsigned CALLS = 200000;
constexpr int ROUNDS = 7;
/** The bytes of a path. */
enum { PATH_BYTES = 2048 };
constexpr double NS_PER_SECOND = 1e9;

#define UNTIMED [[gnu::no_instrument_function]]

static volatile unsigned g_sink;
static pthread_mutex_t g_mutex = PTHREAD_MUTEX_INITIALIZER;

/** The function that the compiler gives its hooks. */
[[gnu::noinline]] static void timed(unsigned value) {
    g_sink = value;
}

/** The same function without them. */
UNTIMED [[gnu::noinline]] static void plain(unsigned value) {
    g_sink = value;
}

/** Calls the function with hooks. */
UNTIMED static void call_timed(unsigned count) {
    for (unsigned i = 0; i < count; i++) {
        timed(i);
    }
}

/** Calls the function without hooks. */
UNTIMED static void call_plain(unsigned count) {
    for (unsigned i = 0; i < count; i++) {
        plain(i);
    }
}

/** Opens and closes a zone. */
UNTIMED static void mark_zones(unsigned count) {
    for (unsigned i = 0; i < count; i++) {
        MOTECH_PROFILE_BEGIN(zone, "Bench Zone", MOTECH_PROFILE_TAG_GAME, MOTECH_PROFILE_WALL);
        g_sink = i;
        MOTECH_PROFILE_END(zone);
    }
}

/** Takes a mutex that nobody holds and gives it back. */
UNTIMED static void take_locks(unsigned count) {
    for (unsigned i = 0; i < count; i++) {
        if (pthread_mutex_lock(&g_mutex) != 0) {
            abort();
        }
        g_sink = i;
        if (pthread_mutex_unlock(&g_mutex) != 0) {
            abort();
        }
    }
}

/** The wall time in seconds. */
UNTIMED static double now(void) {
    struct timespec time;
    if (clock_gettime(CLOCK_MONOTONIC, &time) != 0) {
        abort();
    }
    return (double)time.tv_sec + (double)time.tv_nsec / NS_PER_SECOND;
}

/** The nanoseconds of one turn of a loop, in its fastest round. */
UNTIMED static double cost(void (*loop)(unsigned)) {
    double best = NS_PER_SECOND;
    for (int round = 0; round < ROUNDS; round++) {
        const double began = now();
        loop(CALLS);
        const double spent = now() - began;
        best = spent < best ? spent : best;
    }
    return best / CALLS * NS_PER_SECOND;
}

/** One line of the table. */
typedef struct Case {
    const char *name;
    void (*loop)(unsigned);
    double idle, open;
} Case;

/** Starts a run whose short calls are in the tree alone, as the switch does. */
UNTIMED static MoTechProfiler *begin(const char *folder) {
    const MoTechProfilerConfig config = {.table = MOTECH_TABLE_HEADER(MoTechProfilerConfig),
                                         .product = "bench",
                                         .commit = "bench",
                                         .out_dir = folder,
                                         .budget_ns = 16666667,
                                         .verbosity = MOTECH_PROFILER_BASIC,
                                         .threads = 4,
                                         .spans = 1 << 18,
                                         .allocations = 4096,
                                         .calls = 4096,
                                         .call_min_ns = 100000000};
    MoTechProfiler *run = nullptr;
    if (motech_profiler_create(&config, &run) != MOTECH_OK ||
        motech_profile_bind(motech_profiler_api(run)) != MOTECH_OK) {
        (void)fprintf(stderr, "no run in %s\n", folder);
        exit(1);
    }
    return run;
}

/** Measures every case without a run and in one, and prints the table. */
UNTIMED int main(int argc, char **argv) {
    static Case cases[] = {{"function without hooks", call_plain, 0, 0},
                           {"function with hooks", call_timed, 0, 0},
                           {"zone", mark_zones, 0, 0},
                           {"free mutex, lock and unlock", take_locks, 0, 0}};
    constexpr size_t count = sizeof cases / sizeof cases[0];
    char folder[PATH_BYTES];
    const int length = argc == 2 ? snprintf(folder, sizeof folder, "%s/bench-XXXXXX", argv[1]) : -1;
    if (length < 0 || (size_t)length >= sizeof folder || !mkdtemp(folder)) {
        (void)fprintf(stderr, "usage: %s folder\n", argv[0]);
        return 2;
    }
    for (size_t i = 0; i < count; i++) {
        cases[i].idle = cost(cases[i].loop);
    }
    MoTechProfiler *run = begin(folder);
    for (size_t i = 0; i < count; i++) {
        cases[i].open = cost(cases[i].loop);
    }
    const int unbound = motech_profile_unbind(motech_profiler_api(run));
    const int closed = motech_profiler_close(run); /* MOTECH_ERR_FULL when the writer fell behind */
    (void)printf("%-30s %12s %12s\n", "ns for each", "no run", "in a run");
    for (size_t i = 0; i < count; i++) {
        (void)printf("%-30s %12.1f %12.1f\n", cases[i].name, cases[i].idle, cases[i].open);
    }
    (void)printf("run ended with %s\n", motech_status_name(closed));
    return unbound != MOTECH_OK;
}
