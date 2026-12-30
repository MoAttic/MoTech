#include <stdlib.h>
#include <string.h>

#include "bench.h"

/*
 * The processor time of one whole frame: a physics tick, the poses of a crowd, the sound of a
 * picture and 512 draws with a new state each. The Tiny frame draws every pixel itself, since that
 * target has no GPU. The GL frame ends at the driver, so the work of a driver and a GPU is missing.
 *
 * The split frame is one of 8 views and 16 actors: all 16 have fallen into one heap, and the list
 * and the lights of the views take the place of the 512 draws.
 */

enum : uint32_t { PARTS = 6, TINY = 1, GL = 2, SPLIT = 3 /* of a variant */ };

typedef struct Frame {
    const BenchLoad *loads[PARTS]; /* a frame with fewer parts ends with a null load */
    void *states[PARTS];
} Frame;

/** The load of a group with a name on a number of threads, or nullptr. */
static const BenchLoad *load_on(const BenchGroup *group, const char *name, uint32_t threads) {
    for (size_t i = 0; i < group->count; i++) {
        if (group->loads[i].threads == threads && strcmp(group->loads[i].name, name) == 0) {
            return &group->loads[i];
        }
    }
    return nullptr;
}

static void close_frame(void *state) {
    Frame *f = state;
    for (size_t i = 0; i < PARTS; i++) {
        if (f->states[i]) {
            f->loads[i]->close(f->states[i]);
        }
    }
    free(f);
}

static void *open_frame(const BenchLoad *load) {
    const bool split = load->variant == SPLIT;
    const BenchLoad *physics =
        load_on(&BENCH_PHYSICS, split ? "physics.fallen_heaped" : "physics.jolt", load->threads);
    const BenchLoad *draws = split ? &BENCH_SPLIT.loads[0] : &BENCH_GPU.loads[1];
    if (load->variant == TINY) {
        draws = load_on(&BENCH_TINY_RASTER, "tiny.raster", load->threads);
    }
    Frame *f = physics && draws ? calloc(1, sizeof *f) : nullptr;
    if (!f) {
        return nullptr;
    }
    f->loads[0] = physics;
    f->loads[1] = &BENCH_ANIMATION.loads[0];
    f->loads[2] = &BENCH_AUDIO.loads[0];
    f->loads[3] = &BENCH_AUDIO.loads[1];
    f->loads[4] = draws;
    f->loads[5] = split ? &BENCH_SPLIT.loads[1] : nullptr;
    for (size_t i = 0; i < PARTS && f->loads[i]; i++) {
        f->states[i] = f->loads[i]->open(f->loads[i]);
        if (!f->states[i]) {
            close_frame(f);
            return nullptr;
        }
    }
    return f;
}

static bool step_frame(void *state, uint32_t step) {
    const Frame *f = state;
    bool good = true;
    for (size_t i = 0; good && i < PARTS && f->loads[i]; i++) {
        good = f->loads[i]->step(f->states[i], step);
    }
    return good;
}

static bool finish_frame(void *state, BenchFacts *facts) {
    const Frame *f = state;
    *facts = (BenchFacts){.digest = BENCH_DIGEST, .counters = {{"parts", 0}}};
    for (size_t i = 0; i < PARTS && f->loads[i]; i++) {
        BenchFacts part;
        if (!f->loads[i]->finish(f->states[i], &part)) {
            return false;
        }
        facts->digest = bench_mix(facts->digest, &part.digest, sizeof part.digest);
        facts->counters[0].value++;
    }
    return true;
}

/** The same frame on a number of threads for the physics and for the pixels of the Tiny target. A
 * smoke run has no time for each. */
#define FRAME_LOAD(title, kind, count, ticks, smoke, times)                                        \
    {.name = (title),                                                                              \
     .threads = (count),                                                                           \
     .steps = (ticks),                                                                             \
     .rounds = (times),                                                                            \
     .smoke_steps = (smoke),                                                                       \
     .variant = (kind),                                                                            \
     .open = open_frame,                                                                           \
     .step = step_frame,                                                                           \
     .finish = finish_frame,                                                                       \
     .close = close_frame}

static const BenchLoad TINY_LOADS[] = {FRAME_LOAD("tiny.frame", TINY, 1, 60, 1, 7),
                                       FRAME_LOAD("tiny.frame", TINY, 2, 60, 0, 7),
                                       FRAME_LOAD("tiny.frame", TINY, 4, 60, 1, 7)};
static const BenchLoad GL_LOADS[] = {FRAME_LOAD("gpu.frame", GL, 1, 60, 1, 20),
                                     FRAME_LOAD("gpu.frame", GL, 2, 60, 0, 20),
                                     FRAME_LOAD("gpu.frame", GL, 4, 60, 1, 20)};
/* The heap falls and settles in these ticks, which is when it takes the most. */
static const BenchLoad SPLIT_LOADS[] = {FRAME_LOAD("split.frame", SPLIT, 1, 300, 1, 7),
                                        FRAME_LOAD("split.frame", SPLIT, 4, 300, 0, 7)};

const BenchGroup BENCH_TINY_FRAME = {"tiny_frame", TINY_LOADS,
                                     sizeof TINY_LOADS / sizeof TINY_LOADS[0]};
const BenchGroup BENCH_GPU_FRAME = {"gpu_frame", GL_LOADS, sizeof GL_LOADS / sizeof GL_LOADS[0]};
const BenchGroup BENCH_SPLIT_FRAME = {"split_frame", SPLIT_LOADS,
                                      sizeof SPLIT_LOADS / sizeof SPLIT_LOADS[0]};
