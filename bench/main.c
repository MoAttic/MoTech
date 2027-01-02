#include <stdio.h>
#include <string.h>

#include "bench.h"
#include "test_host.h"

/*
 * Measures the engine and writes a JSON report to stdout.
 *
 *   motech_bench bench <commit>           every load, for numbers that are kept
 *   motech_bench bench <commit> <group>   every load of one group
 *   motech_bench smoke <group>            a few steps of one group, as a unit test
 */

static const BenchGroup *const GROUPS[] = {
    &BENCH_TINY_SCENE, &BENCH_TINY_RASTER, &BENCH_TINY_SCALE, &BENCH_GPU,       &BENCH_AUDIO,
    &BENCH_CLOCK,      &BENCH_SPLIT,       &BENCH_TRI_TREE,   &BENCH_NVIEW,
#if MOTECH_BENCH_PLUGINS
    &BENCH_PHYSICS,    &BENCH_ANIMATION,   &BENCH_TINY_FRAME, &BENCH_GPU_FRAME, &BENCH_SPLIT_FRAME,
#endif
};
constexpr size_t GROUP_COUNT = sizeof GROUPS / sizeof GROUPS[0];

/** Runs the loads of a group. Neighbors of one name differ in their threads alone, so their results
 * must be the same. */
static bool run_group(const BenchGroup *group, bool smoke, bool first) {
    BenchResult last = {0};
    for (size_t i = 0; i < group->count; i++) {
        const BenchLoad *load = &group->loads[i];
        if (smoke && load->smoke_steps == 0) {
            continue;
        }
        BenchResult result;
        if (!bench_measure(load, smoke, &result)) {
            return false;
        }
        const bool same_work = last.load && strcmp(last.load->name, load->name) == 0;
        if (same_work && last.facts.digest != result.facts.digest) {
            (void)fprintf(stderr, "motech_bench: %s: CHECK failed: threads change no result\n",
                          load->name);
            return false;
        }
        bench_report_result(&result, first && i == 0);
        last = result;
    }
    return true;
}

static bool run_all(const char *commit) {
    bool good = true;
    bench_report_begin(false, commit);
    for (size_t i = 0; good && i < GROUP_COUNT; i++) {
        good = run_group(GROUPS[i], false, i == 0);
    }
    bench_report_end();
    return good;
}

/** The group of a name, or nullptr with a line on stderr. */
static const BenchGroup *find_group(const char *name) {
    for (size_t i = 0; i < GROUP_COUNT; i++) {
        if (strcmp(GROUPS[i]->name, name) == 0) {
            return GROUPS[i];
        }
    }
    (void)fprintf(stderr, "motech_bench: no group %s\n", name);
    return nullptr;
}

static bool run_one(const char *name, bool smoke, const char *commit) {
    const BenchGroup *group = find_group(name);
    if (!group) {
        return false;
    }
    bench_report_begin(smoke, commit);
    const bool good = run_group(group, smoke, true);
    bench_report_end();
    return good;
}

static bool run_smoke(const char *name) {
#if MOTECH_BENCH_TIMED
    constexpr int64_t BUDGET_US = 100000;
    test_host_limit_cpu(BUDGET_US);
#endif
    return run_one(name, true, "");
}

int main(int argc, char **argv) {
    bool good = false;
    if (argc == 3 && strcmp(argv[1], "bench") == 0) {
        good = run_all(argv[2]);
    } else if (argc == 4 && strcmp(argv[1], "bench") == 0) {
        good = run_one(argv[3], false, argv[2]);
    } else if (argc == 3 && strcmp(argv[1], "smoke") == 0) {
        good = run_smoke(argv[2]);
    } else {
        (void)fprintf(stderr, "usage: motech_bench bench <commit> [group] | smoke <group>\n");
    }
    const bool written = fflush(stdout) == 0 && ferror(stdout) == 0;
    return good && written ? 0 : 1;
}
