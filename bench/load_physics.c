#include <stdlib.h>

#include "bench.h"
#include "motech_jolt.h"
#include "people.h"

/* 24 people of 11 bones and 60 crates fall onto a level mesh. Every body stays awake for the two
 * seconds of a round, so the worker threads of the plugin share each step. */

enum : uint32_t {
    TICKS = 60, /* a second */
    CROWD = 24,
    CROWD_ROW = 6,
    CRATES = 60,
    CRATE_ROW = 10,
    BODIES_MOST = 512
};
constexpr size_t STATE_MOST = 1048576;

typedef struct Pile {
    MoTechJolt *plugin;
    const MoTechPhysicsApi *api;
    MoTechPhysicsWorld *world;
} Pile;

static void close_pile(void *state) {
    Pile *p = state;
    if (p->world) {
        p->api->world_destroy(p->world);
    }
    motech_jolt_destroy(p->plugin);
    free(p);
}

static bool open_world(Pile *p, uint32_t threads) {
    const MoTechPhysicsConfig config = {.table = MOTECH_TABLE_HEADER(MoTechPhysicsConfig),
                                        .tick_rate = {TICKS, MOTECH_NS_PER_SECOND},
                                        .gravity = {0, -9.81f, 0},
                                        .max_bodies = BODIES_MOST,
                                        .max_ragdolls = CROWD,
                                        .threads = threads,
                                        .max_speed = 25.0f,
                                        .max_spin = 25.0f,
                                        .max_kick = 15.0f,
                                        .rest_speed = 0.05f,
                                        .rest_seconds = 0.5f,
                                        .state_bytes = STATE_MOST,
                                        .collision_steps = 1};
    if (motech_jolt_create(&p->plugin) != MOTECH_OK) {
        return false;
    }
    p->api = motech_jolt_api(p->plugin);
    return p->api->world_create(p->api->self, &config, &p->world) == MOTECH_OK &&
           people_add_level(p->api, p->world);
}

static bool add_person(const Pile *p, uint32_t who) {
    MoTechRagdollJoint joints[BONES];
    const uint32_t row = who / CROWD_ROW;
    const MoTechVec3 at = {(float)(who % CROWD_ROW) * 0.9f - 2.5f, 0.2f + 0.5f * (float)(who % 3),
                           (float)row * 0.9f - 2.0f};
    const MoTechVec3 push = {0.5f, 0, who % 2 == 0 ? 2.0f : -2.0f};
    const MoTechRagdollDesc desc = {joints, BONES};
    MoTechRagdollId id = 0;
    return people_make(joints, at, push) &&
           p->api->ragdoll_create(p->world, &desc, &id) == MOTECH_OK;
}

static bool add_crate(const Pile *p, uint32_t i) {
    const uint32_t row = i / CRATE_ROW;
    const MoTechBodyDesc crate = {.shape = MOTECH_SHAPE_BOX,
                                  .motion = MOTECH_MOTION_FREE,
                                  .size = {0.2f, 0.2f, 0.2f},
                                  .position = {(float)(i % CRATE_ROW) * 0.5f - 2.3f,
                                               3.0f + (float)row * 0.5f,
                                               (float)(i % 4) * 0.7f - 1.0f},
                                  .rotation = {0, 0, 0, 1},
                                  .mass = 8.0f,
                                  .friction = 0.5f,
                                  .group = 1,
                                  .mask = 1};
    MoTechBodyId id = 0;
    return p->api->body_create(p->world, &crate, &id) == MOTECH_OK;
}

static void *open_pile(const BenchLoad *load) {
    Pile *p = calloc(1, sizeof *p);
    if (!p) {
        return nullptr;
    }
    bool good = open_world(p, load->threads);
    for (uint32_t i = 0; good && i < CROWD; i++) {
        good = add_person(p, i);
    }
    for (uint32_t i = 0; good && i < CRATES; i++) {
        good = add_crate(p, i);
    }
    if (!good) {
        close_pile(p);
        return nullptr;
    }
    return p;
}

static bool step_pile(void *state, uint32_t) {
    const Pile *p = state;
    return p->api->step(p->world) == MOTECH_OK;
}

static bool finish_pile(void *state, BenchFacts *facts) {
    const Pile *p = state;
    MoTechJoltScratch scratch;
    *facts = (BenchFacts){0};
    if (p->api->state_hash(p->world, &facts->digest) != MOTECH_OK ||
        motech_jolt_scratch(p->world, &scratch) != MOTECH_OK) {
        return false;
    }
    facts->counters[0] = (BenchCounter){"people", CROWD};
    facts->counters[1] = (BenchCounter){"bodies", CROWD * BONES + CRATES};
    facts->counters[2] = (BenchCounter){"scratch_peak_bytes", scratch.peak_bytes};
    facts->counters[3] = (BenchCounter){"scratch_heap_fallbacks", scratch.heap_fallbacks};
    return true;
}

/** The same pile on a number of threads. */
#define JOLT_LOAD(count)                                                                           \
    {.name = "physics.jolt",                                                                       \
     .threads = (count),                                                                           \
     .steps = 2 * TICKS,                                                                           \
     .rounds = 60,                                                                                 \
     .smoke_steps = 2,                                                                             \
     .open = open_pile,                                                                            \
     .step = step_pile,                                                                            \
     .finish = finish_pile,                                                                        \
     .close = close_pile}

static const BenchLoad LOADS[] = {JOLT_LOAD(1), JOLT_LOAD(2), JOLT_LOAD(4)};

const BenchGroup BENCH_PHYSICS = {"physics", LOADS, sizeof LOADS / sizeof LOADS[0]};
