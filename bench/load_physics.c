#include <stdlib.h>

#include "bench.h"
#include "motech_jolt.h"
#include "people.h"

/* 24 people of 11 bones and 60 crates fall onto a level mesh. Every body stays awake for the two
 * seconds of a round, so the worker threads of the plugin share each step.
 *
 * The fallen are 16 people of boxes in the world of a game that keeps its dead: 240 steps a second,
 * room for 4096 bodies and 20 seconds, in which they fall, settle and sleep. Heaped they fall on
 * one place, and spread each lies alone. */

enum : uint32_t {
    TICKS = 60, /* a second */
    CROWD = 24,
    CROWD_ROW = 6,
    CRATES = 60,
    CRATE_ROW = 10,
    BODIES_MOST = 512,
    FALLEN = 16,
    FALLEN_ROW = 4,
    FALLEN_TICKS = 20 * TICKS,
    FALLEN_STEPS = 4, /* of the world in a tick */
    FALLEN_RATE = FALLEN_STEPS * TICKS,
    FALLEN_BODIES_MOST = 4096
};
constexpr size_t STATE_MOST = 1048576;
constexpr size_t FALLEN_STATE_MOST = 4194304;
constexpr float HEAPED = 0.35f; /* metres from one person to the next */
constexpr float SPREAD = 2.2f;

/** How the 16 lie. */
enum : uint32_t { FALLEN_HEAPED, FALLEN_SPREAD };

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

/** Makes a world and its level. */
static bool open_world(Pile *p, const MoTechPhysicsConfig *config) {
    if (motech_jolt_create(&p->plugin) != MOTECH_OK) {
        return false;
    }
    p->api = motech_jolt_api(p->plugin);
    return p->api->world_create(p->api->self, config, &p->world) == MOTECH_OK &&
           people_add_level(p->api, p->world);
}

static bool open_crowd_world(Pile *p, uint32_t threads) {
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
    return open_world(p, &config);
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
    bool good = open_crowd_world(p, load->threads);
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

/** A person of boxes, as a game cuts them from the skin of its fighters. */
static bool add_fallen(const Pile *p, uint32_t who, float apart) {
    MoTechRagdollJoint joints[BONES];
    constexpr float MIDDLE = 0.5f * (float)(FALLEN_ROW - 1);
    const uint32_t row = who / FALLEN_ROW;
    const MoTechVec3 at = {((float)(who % FALLEN_ROW) - MIDDLE) * apart,
                           0.1f + 0.3f * (float)(who % 5), ((float)row - MIDDLE) * apart};
    const MoTechVec3 push = {who % 3 == 0 ? 1.5f : -1.0f, 0, who % 2 == 0 ? 2.0f : -2.0f};
    const MoTechRagdollDesc desc = {joints, BONES};
    MoTechRagdollId id = 0;
    if (!people_make(joints, at, push)) {
        return false;
    }
    for (size_t i = 0; i < BONES; i++) {
        MoTechBodyDesc *body = &joints[i].body;
        body->shape = MOTECH_SHAPE_BOX;
        body->size = motech_vec3(body->size.x, body->size.y + body->size.x, body->size.x);
        body->friction = 0.8f;
        body->spin_damping = 0.3f;
        joints[i].friction_torque = 0.5f;
    }
    return p->api->ragdoll_create(p->world, &desc, &id) == MOTECH_OK;
}

static void *open_fallen(const BenchLoad *load) {
    const MoTechPhysicsConfig config = {.table = MOTECH_TABLE_HEADER(MoTechPhysicsConfig),
                                        .tick_rate = {FALLEN_RATE, MOTECH_NS_PER_SECOND},
                                        .gravity = {0, -9.81f, 0},
                                        .max_bodies = FALLEN_BODIES_MOST,
                                        .max_ragdolls = FALLEN,
                                        .threads = load->threads,
                                        .max_speed = 50.0f,
                                        .max_spin = 40.0f,
                                        .max_kick = 20.0f,
                                        .rest_speed = 0.05f,
                                        .rest_seconds = 1.0f,
                                        .state_bytes = FALLEN_STATE_MOST,
                                        .collision_steps = 1};
    Pile *p = calloc(1, sizeof *p);
    if (!p) {
        return nullptr;
    }
    bool good = open_world(p, &config);
    for (uint32_t i = 0; good && i < FALLEN; i++) {
        good = add_fallen(p, i, load->variant == FALLEN_HEAPED ? HEAPED : SPREAD);
    }
    if (!good) {
        close_pile(p);
        return nullptr;
    }
    return p;
}

static bool step_fallen(void *state, uint32_t) {
    const Pile *p = state;
    bool good = true;
    for (uint32_t i = 0; good && i < FALLEN_STEPS; i++) {
        good = p->api->step(p->world) == MOTECH_OK;
    }
    return good;
}

/** Counts the bones that still move. The slots of a new world give their ids in order. */
static bool finish_fallen(void *state, BenchFacts *facts) {
    const Pile *p = state;
    constexpr uint32_t LEVEL_BODIES = 2;
    uint64_t awake = 0;
    *facts = (BenchFacts){0};
    for (uint32_t i = 0; i < FALLEN * BONES; i++) {
        MoTechBodyState bone;
        if (p->api->body_state(p->world, LEVEL_BODIES + i + 1, &bone) != MOTECH_OK) {
            return false;
        }
        awake += bone.resting == 0 ? 1 : 0;
    }
    facts->counters[0] = (BenchCounter){"people", FALLEN};
    facts->counters[1] = (BenchCounter){"bones", FALLEN * BONES};
    facts->counters[2] = (BenchCounter){"bones_awake_at_end", awake};
    return p->api->state_hash(p->world, &facts->digest) == MOTECH_OK;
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

/** The fallen in one way to lie, on a number of threads. A smoke run has time for the heap alone.
 */
#define FALLEN_LOAD(title, lie, smoke, count)                                                      \
    {.name = (title),                                                                              \
     .threads = (count),                                                                           \
     .steps = FALLEN_TICKS,                                                                        \
     .rounds = 5,                                                                                  \
     .smoke_steps = (smoke),                                                                       \
     .variant = (lie),                                                                             \
     .open = open_fallen,                                                                          \
     .step = step_fallen,                                                                          \
     .finish = finish_fallen,                                                                      \
     .close = close_pile}

static const BenchLoad LOADS[] = {JOLT_LOAD(1),
                                  JOLT_LOAD(2),
                                  JOLT_LOAD(4),
                                  FALLEN_LOAD("physics.fallen_heaped", FALLEN_HEAPED, 1, 1),
                                  FALLEN_LOAD("physics.fallen_heaped", FALLEN_HEAPED, 1, 4),
                                  FALLEN_LOAD("physics.fallen_spread", FALLEN_SPREAD, 0, 1),
                                  FALLEN_LOAD("physics.fallen_spread", FALLEN_SPREAD, 0, 4)};

const BenchGroup BENCH_PHYSICS = {"physics", LOADS, sizeof LOADS / sizeof LOADS[0]};
