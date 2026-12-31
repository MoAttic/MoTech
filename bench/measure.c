#include <inttypes.h>
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "bench.h"

constexpr double NS_PER_US = 1000.0;
constexpr double US_PER_SECOND = 1.0e6;
constexpr size_t LINE = 256;

/** The time of a clock in microseconds. */
static double now_us(clockid_t clock) {
    struct timespec at = {0};
    if (clock_gettime(clock, &at) != 0) {
        abort(); /* both clocks exist on every Linux */
    }
    return (double)at.tv_sec * US_PER_SECOND + (double)at.tv_nsec / NS_PER_US;
}

bool bench_proc_line(const char *path, const char *key, char *out, size_t capacity) {
    char line[LINE];
    const size_t length = strlen(key);
    bool found = false;
    FILE *file = fopen(path, "r");
    if (!file) {
        return false;
    }
    while (!found && fgets(line, sizeof line, file)) {
        found = strncmp(line, key, length) == 0;
    }
    if (fclose(file) != 0 || !found) {
        return false;
    }
    const char *text = line + length + strspn(line + length, " \t:");
    const size_t size = strcspn(text, "\n");
    if (size >= capacity) {
        return false;
    }
    memcpy(out, text, size);
    out[size] = 0;
    return true;
}

/** Reads a size of this process in KiB. */
static bool read_kib(const char *key, uint64_t *out) {
    char text[LINE];
    if (!bench_proc_line("/proc/self/status", key, text, sizeof text)) {
        return false;
    }
    char *end = nullptr;
    *out = strtoull(text, &end, 10);
    return end != text;
}

/** Gives freed memory back and lets the peak of the process start again from what it holds. */
static bool restart_peak(void) {
    (void)malloc_trim(0);
    FILE *file = fopen("/proc/self/clear_refs", "w");
    if (!file) {
        return false;
    }
    const bool wrote = fputs("5", file) >= 0;
    return fclose(file) == 0 && wrote;
}

static int by_size(const void *a, const void *b) {
    const double left = *(const double *)a;
    const double right = *(const double *)b;
    return (left > right) - (left < right);
}

/** The measured times of a load. */
typedef struct Times {
    double least_us[BENCH_STEPS_MOST];
    double cpu_us; /* the least one of a whole round */
} Times;

/** Plays one round and keeps the least time of each step. */
static bool play_round(const BenchLoad *load, uint32_t steps, Times *times, BenchFacts *facts) {
    void *state = load->open(load);
    if (!state) {
        return false;
    }
    bool good = true;
    const double cpu = now_us(CLOCK_PROCESS_CPUTIME_ID);
    for (uint32_t i = 0; good && i < steps; i++) {
        const double before = now_us(CLOCK_MONOTONIC);
        good = load->step(state, i);
        const double took = now_us(CLOCK_MONOTONIC) - before;
        times->least_us[i] = took < times->least_us[i] ? took : times->least_us[i];
    }
    const double used = now_us(CLOCK_PROCESS_CPUTIME_ID) - cpu;
    times->cpu_us = used < times->cpu_us ? used : times->cpu_us;
    good = good && load->finish(state, facts);
    load->close(state);
    return good;
}

/** Turns the times of the steps into the numbers of the report. */
static void sum_up(Times *times, uint32_t steps, BenchResult *out) {
    double sum = 0.0;
    for (uint32_t i = 0; i < steps; i++) {
        sum += times->least_us[i];
    }
    qsort(times->least_us, steps, sizeof times->least_us[0], by_size);
    out->mean_us = sum / steps;
    out->p50_us = times->least_us[steps / 2];
    out->p95_us = times->least_us[(size_t)steps * 95 / 100];
    out->worst_us = times->least_us[steps - 1];
    out->cpu_us = times->cpu_us / steps;
}

/** Holds the worst step against the time that the target gives one picture. */
static void judge(BenchResult *out) {
    if (out->load->budget_hz == 0) {
        return;
    }
    out->budget_us = US_PER_SECOND / out->load->budget_hz;
    out->within_budget = out->worst_us <= out->budget_us;
}

/** Says which load failed and how. */
static bool failed(const BenchLoad *load, const char *what) {
    (void)fprintf(stderr, "motech_bench: %s on %" PRIu32 " threads: CHECK failed: %s\n", load->name,
                  load->threads, what);
    return false;
}

bool bench_measure(const BenchLoad *load, bool smoke, BenchResult *out) {
    static Times times;
    const uint32_t steps = smoke ? load->smoke_steps : load->steps;
    const uint32_t rounds = smoke ? 2 : load->rounds; /* two are enough to compare */
    *out = (BenchResult){.load = load, .steps = steps, .rounds = rounds};
    if (rounds == 0 || steps == 0 || steps > BENCH_STEPS_MOST) {
        return failed(load, "the steps fit the table");
    }
    times.cpu_us = 1.0e300;
    for (uint32_t i = 0; i < steps; i++) {
        times.least_us[i] = 1.0e300;
    }
    if (!restart_peak() || !read_kib("VmRSS", &out->rss_before_kib)) {
        return failed(load, "the memory of the process is read");
    }
    for (uint32_t round = 0; round < rounds; round++) {
        BenchFacts facts = {0};
        if (!play_round(load, steps, &times, &facts)) {
            return failed(load, "every call succeeds");
        }
        if (round > 0 && facts.digest != out->facts.digest) {
            return failed(load, "two rounds give the same result");
        }
        out->facts = facts;
    }
    if (!read_kib("VmHWM", &out->rss_peak_kib)) {
        return failed(load, "the peak of the process is read");
    }
    sum_up(&times, steps, out);
    judge(out);
    return true;
}
