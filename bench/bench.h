#ifndef MOTECH_BENCH_H
#define MOTECH_BENCH_H

#include <stddef.h>
#include <stdint.h>

/*
 * The seam between the loads and what measures them. A load does the same work in every round, so a
 * step has one least time over the rounds, and its digest tells that the work was the same.
 */

enum : uint32_t { BENCH_COUNTERS = 8, BENCH_STEPS_MOST = 2048 };

/** The start of a digest. */
constexpr uint64_t BENCH_DIGEST = 14695981039346656037ull;

/** One number about a load beside its time. */
typedef struct BenchCounter {
    const char *name;
    uint64_t value; /* of one step */
} BenchCounter;

/** What a load tells after its last step. */
typedef struct BenchFacts {
    uint64_t digest; /* of all results, equal in every round and on any number of threads */
    BenchCounter counters[BENCH_COUNTERS]; /* a null name ends them */
} BenchFacts;

/** One piece of work to measure. */
typedef struct BenchLoad BenchLoad;
struct BenchLoad {
    const char *name;
    uint32_t threads;
    uint32_t steps;       /* of a round, at most BENCH_STEPS_MOST */
    uint32_t rounds;      /* more of them find more steps that no other program disturbed */
    uint32_t smoke_steps; /* 0 leaves the load out of a smoke run */
    uint32_t variant;     /* tells the loads of one open function apart */
    uint32_t budget_hz;   /* pictures a second that its target asks for, 0 when it has no target */
    void *(*open)(const BenchLoad *load); /* nullptr on failure */
    bool (*step)(void *state, uint32_t step);
    bool (*finish)(void *state, BenchFacts *facts);
    void (*close)(void *state);
};

/** The loads of one part of the engine. */
typedef struct BenchGroup {
    const char *name;
    const BenchLoad *loads;
    size_t count;
} BenchGroup;

/* The Tiny target has no GPU, so its loads draw on the processor alone. */
extern const BenchGroup BENCH_TINY_SCENE;
extern const BenchGroup BENCH_TINY_RASTER;
extern const BenchGroup BENCH_TINY_SCALE;
/* The GL device, for machines with a GPU. */
extern const BenchGroup BENCH_GPU;
/* A split screen of 8 views with 16 actors: its list on the GL device, and its lights. */
extern const BenchGroup BENCH_SPLIT;
/* One arena in 1 to 64 views that split one picture of a fixed size. */
extern const BenchGroup BENCH_NVIEW;
extern const BenchGroup BENCH_AUDIO;
extern const BenchGroup BENCH_CLOCK;
extern const BenchGroup BENCH_TRI_TREE;
/* These need the plugins. */
extern const BenchGroup BENCH_PHYSICS;
extern const BenchGroup BENCH_ANIMATION;
extern const BenchGroup BENCH_TINY_FRAME;
extern const BenchGroup BENCH_GPU_FRAME;
extern const BenchGroup BENCH_SPLIT_FRAME;

/** What one load took. A time of a step is its least one over the rounds. */
typedef struct BenchResult {
    const BenchLoad *load;
    uint32_t steps, rounds;
    double mean_us, p50_us, p95_us, worst_us;
    double cpu_us; /* the processor time of a step, over all threads */
    double budget_us;   /* the time of one picture at budget_hz, 0 when the load has no target */
    bool within_budget; /* the worst step is no longer than budget_us; false with no target */
    uint64_t rss_before_kib;
    uint64_t rss_peak_kib;
    BenchFacts facts;
} BenchResult;

/** Runs a load. False with a line on stderr when a call fails or two rounds differ. */
bool bench_measure(const BenchLoad *load, bool smoke, BenchResult *out);

/** Writes the JSON report to stdout: first the start, then each result, then the end. */
void bench_report_begin(bool smoke, const char *commit);
void bench_report_result(const BenchResult *result, bool first);
void bench_report_end(void);

/** Reads the first line of a file under /proc that starts with `key` and writes what follows. */
bool bench_proc_line(const char *path, const char *key, char *out, size_t capacity);

/** Adds bytes to a digest. */
static inline uint64_t bench_mix(uint64_t digest, const void *data, size_t size) {
    constexpr uint64_t PRIME = 1099511628211ull;
    const unsigned char *bytes = data;
    for (size_t i = 0; i < size; i++) {
        digest = (digest ^ bytes[i]) * PRIME;
    }
    return digest;
}

/** Adds whole pixels to a digest, which is much faster than their bytes. */
static inline uint64_t bench_mix_pixels(uint64_t digest, const uint32_t *pixels, size_t count) {
    constexpr uint64_t PRIME = 1099511628211ull;
    for (size_t i = 0; i < count; i++) {
        digest = (digest ^ pixels[i]) * PRIME;
    }
    return digest;
}

/** The next number of a fixed row that is the same on every machine. */
static inline uint32_t bench_next(uint32_t *seed) {
    *seed = *seed * 1664525u + 1013904223u;
    return *seed >> 8u;
}

#endif
