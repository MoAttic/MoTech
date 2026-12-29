#include <math.h>
#include <stdlib.h>

#include "bench.h"
#include "motech/picture_clock.h"

/* The picture clock on a 120 Hz display whose loop wakes up early or late by up to 0.84 ms. One
 * call is too short for a timer, so a step is a thousand pictures. */

constexpr double NS = 1.0e9;
constexpr double DISPLAY_HZ = 120.0;
constexpr double LATE = 0.84e-3;
constexpr uint32_t PICTURES = 1000;

typedef struct Show {
    MoTechPictureClock clock;
    uint32_t seed;
    uint64_t picture;
    double worst; /* the largest error of a step after the first thousand pictures, in seconds */
    uint64_t digest;
} Show;

static void *open_show(const BenchLoad *) {
    Show *s = calloc(1, sizeof *s);
    if (s) {
        s->seed = 7;
        s->digest = BENCH_DIGEST;
    }
    return s;
}

static bool show_pictures(void *state, uint32_t step) {
    Show *s = state;
    double sum = 0.0;
    for (uint32_t i = 0; i < PICTURES; i++) {
        const uint32_t drawn = bench_next(&s->seed);
        const double noise = (double)drawn / 8388607.5 - 1.0;
        const double shown = (double)s->picture / DISPLAY_HZ + 5.0 + LATE * noise;
        const double took =
            motech_picture_clock_step(&s->clock, (uint64_t)llround(shown * NS), NS / DISPLAY_HZ);
        s->worst = step > 0 ? fmax(s->worst, fabs(took - 1.0 / DISPLAY_HZ)) : 0.0;
        s->picture++;
        sum += took;
    }
    s->digest = bench_mix(s->digest, &sum, sizeof sum);
    return isfinite(sum);
}

static bool finish_show(void *state, BenchFacts *facts) {
    const Show *s = state;
    *facts = (BenchFacts){.digest = s->digest,
                          .counters = {{"pictures", PICTURES},
                                       {"wake_error_ns", (uint64_t)(LATE * NS)},
                                       {"worst_step_error_ns", (uint64_t)(s->worst * NS)}}};
    return true;
}

static const BenchLoad LOADS[] = {{.name = "clock.picture",
                                   .threads = 1,
                                   .steps = 200,
                                   .rounds = 40,
                                   .smoke_steps = 4,
                                   .open = open_show,
                                   .step = show_pictures,
                                   .finish = finish_show,
                                   .close = free}};

const BenchGroup BENCH_CLOCK = {"clock", LOADS, sizeof LOADS / sizeof LOADS[0]};
