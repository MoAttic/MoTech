#include "check.h"
#include "motech/gib.h"
#include "ref_physics.h"

/* The seam over the reference plugin, which has no contacts and never sleeps on its own. */

static const MoTechGibLimits LIMITS = {{-10, -10, -10}, {10, 10, 10}, 0};

static MoTechBodyDesc chunk(float x) {
    return (MoTechBodyDesc){.shape = MOTECH_SHAPE_SPHERE,
                            .motion = MOTECH_MOTION_FREE,
                            .size = {0.1f, 0, 0},
                            .position = {x, 0, 0},
                            .rotation = {0, 0, 0, 1},
                            .mass = 1,
                            .group = 1,
                            .mask = 1};
}

static MoTechPhysicsWorld *open_world(const MoTechPhysicsApi *api, uint64_t rate) {
    MoTechPhysicsConfig config = {.table = MOTECH_TABLE_HEADER(MoTechPhysicsConfig),
                                  .tick_rate = {rate, MOTECH_NS_PER_SECOND},
                                  .gravity = {0, -10, 0},
                                  .max_bodies = 4,
                                  .max_ragdolls = 1,
                                  .threads = 1,
                                  .max_speed = 100,
                                  .max_spin = 25,
                                  .max_kick = 15,
                                  .rest_speed = 0.05f,
                                  .rest_seconds = 0.5f,
                                  .state_bytes = 1 << 20,
                                  .collision_steps = 1};
    MoTechPhysicsWorld *world = nullptr;
    CHECK_EQ(api->world_create(api->self, &config, &world), MOTECH_OK);
    return world;
}

/* A chunk at x, thrown with no push. */
static MoTechGibThrow dropped(float x) {
    return (MoTechGibThrow){.body = chunk(x)};
}

static void test_spawn_refusals(const MoTechPhysicsApi *api, MoTechPhysicsWorld *world) {
    const MoTechVec3 wild = {NAN, 0, 0};
    MoTechGibThrow thrown = dropped(0);
    MoTechBodyId id = 7;
    CHECK_EQ(motech_gib_spawn(nullptr, world, &thrown, &id), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_gib_spawn(api, nullptr, &thrown, &id), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_gib_spawn(api, world, nullptr, &id), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_gib_spawn(api, world, &thrown, nullptr), MOTECH_ERR_INVALID);
    thrown.impulse = wild;
    CHECK_EQ(motech_gib_spawn(api, world, &thrown, &id), MOTECH_ERR_INVALID);
    thrown = dropped(0);
    thrown.point = &wild;
    CHECK_EQ(motech_gib_spawn(api, world, &thrown, &id), MOTECH_ERR_INVALID);
    thrown = dropped(0);
    thrown.body.motion = MOTECH_MOTION_MOVED;
    thrown.body.mass = 0;
    CHECK_EQ(motech_gib_spawn(api, world, &thrown, &id), MOTECH_ERR_INVALID);
    thrown = dropped(0);
    thrown.body.shape = MOTECH_SHAPE_BOX;
    thrown.body.size = (MoTechVec3){1, 1, 1};
    CHECK_EQ(motech_gib_spawn(api, world, &thrown, &id), MOTECH_ERR_UNSUPPORTED);
    CHECK_EQ(id, 7u);
    MoTechPhysicsApi broken = *api;
    broken.body_impulse = nullptr;
    thrown = dropped(0);
    CHECK_EQ(motech_gib_spawn(&broken, world, &thrown, &id), MOTECH_ERR_CONTRACT);
}

static void test_cull_refusals(const MoTechPhysicsApi *api, MoTechPhysicsWorld *world) {
    MoTechBodyId gibs[1] = {0};
    size_t count = 1;
    MoTechGibLimits bad = LIMITS;
    CHECK_EQ(motech_gib_cull(nullptr, world, &LIMITS, gibs, &count), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_gib_cull(api, nullptr, &LIMITS, gibs, &count), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_gib_cull(api, world, nullptr, gibs, &count), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_gib_cull(api, world, &LIMITS, nullptr, &count), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_gib_cull(api, world, &LIMITS, gibs, nullptr), MOTECH_ERR_INVALID);
    bad.low.y = bad.high.y;
    CHECK_EQ(motech_gib_cull(api, world, &bad, gibs, &count), MOTECH_ERR_INVALID);
    bad = LIMITS;
    bad.high.z = INFINITY;
    CHECK_EQ(motech_gib_cull(api, world, &bad, gibs, &count), MOTECH_ERR_INVALID);
    bad = LIMITS;
    bad.cull_resting = 2;
    CHECK_EQ(motech_gib_cull(api, world, &bad, gibs, &count), MOTECH_ERR_INVALID);
    CHECK_EQ(count, 1u);
}

static void test_cull(const MoTechPhysicsApi *api, MoTechPhysicsWorld *world) {
    MoTechBodyId gibs[3] = {0};
    const float at[3] = {0, 20, 1};
    for (size_t i = 0; i < 3; i++) {
        const MoTechGibThrow thrown = dropped(at[i]);
        CHECK_EQ(motech_gib_spawn(api, world, &thrown, &gibs[i]), MOTECH_OK);
    }
    const MoTechBodyId first = gibs[0];
    const MoTechBodyId last = gibs[2];
    MoTechBodyState state;
    size_t count = 3;
    CHECK_EQ(motech_gib_cull(api, world, &LIMITS, gibs, &count), MOTECH_OK);
    CHECK_EQ(count, 2u);
    CHECK(gibs[0] == first && gibs[1] == last);

    /* an id that is gone stops the call and stays in the list with the ids after it */
    CHECK_EQ(api->body_destroy(world, first), MOTECH_OK);
    CHECK_EQ(motech_gib_cull(api, world, &LIMITS, gibs, &count), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(count, 2u);
    CHECK(gibs[0] == first && gibs[1] == last);
    CHECK_EQ(api->body_state(world, last, &state), MOTECH_OK);
}

/* NaN and infinity in any part of a throw or of the limits, and a broken table. */
static void test_hostile(const MoTechPhysicsApi *api, MoTechPhysicsWorld *world) {
    static const float wild[] = {NAN, INFINITY, -INFINITY};
    MoTechBodyId id = 7;
    MoTechBodyId gibs[1] = {0};
    size_t count = 1;
    for (size_t i = 0; i < 3; i++) {
        const MoTechVec3 point = {0, 0, wild[i]};
        MoTechGibThrow thrown = dropped(0);
        thrown.impulse.y = wild[i];
        CHECK_EQ(motech_gib_spawn(api, world, &thrown, &id), MOTECH_ERR_INVALID);
        thrown = dropped(0);
        thrown.point = &point;
        CHECK_EQ(motech_gib_spawn(api, world, &thrown, &id), MOTECH_ERR_INVALID);
        thrown = dropped(wild[i]);
        CHECK_EQ(motech_gib_spawn(api, world, &thrown, &id), MOTECH_ERR_INVALID);
        thrown = dropped(0);
        thrown.body.velocity.z = wild[i];
        CHECK_EQ(motech_gib_spawn(api, world, &thrown, &id), MOTECH_ERR_INVALID);
        thrown = dropped(0);
        thrown.body.mass = wild[i];
        CHECK_EQ(motech_gib_spawn(api, world, &thrown, &id), MOTECH_ERR_INVALID);
        MoTechGibLimits bad = LIMITS;
        bad.low.x = wild[i];
        CHECK_EQ(motech_gib_cull(api, world, &bad, gibs, &count), MOTECH_ERR_INVALID);
    }
    CHECK_EQ(id, 7u);
    MoTechGibLimits bad = LIMITS;
    bad.high.x = bad.low.x - 1;
    CHECK_EQ(motech_gib_cull(api, world, &bad, gibs, &count), MOTECH_ERR_INVALID);
    bad = LIMITS;
    bad.cull_resting = UINT32_MAX;
    CHECK_EQ(motech_gib_cull(api, world, &bad, gibs, &count), MOTECH_ERR_INVALID);
    CHECK_EQ(count, 1u);
    MoTechPhysicsApi old = *api;
    old.table.abi_version = 0;
    CHECK_EQ(motech_gib_cull(&old, world, &LIMITS, gibs, &count), MOTECH_ERR_VERSION);
    count = 0;
    CHECK_EQ(motech_gib_cull(api, world, &LIMITS, gibs, &count), MOTECH_OK);
    CHECK_EQ(count, 0u);
}

/* The faces of the box are inside it. */
static void test_faces(const MoTechPhysicsApi *api, MoTechPhysicsWorld *world) {
    MoTechBodyId gibs[2] = {0};
    const float at[2] = {-10, 10};
    for (size_t i = 0; i < 2; i++) {
        const MoTechGibThrow thrown = dropped(at[i]);
        CHECK_EQ(motech_gib_spawn(api, world, &thrown, &gibs[i]), MOTECH_OK);
    }
    size_t count = 2;
    CHECK_EQ(motech_gib_cull(api, world, &LIMITS, gibs, &count), MOTECH_OK);
    CHECK_EQ(count, 2u);
    for (size_t i = 0; i < 2; i++) {
        CHECK_EQ(api->body_destroy(world, gibs[i]), MOTECH_OK);
    }
}

/* Faults and sleep that the reference plugin never produces. */
static int asleep(MoTechPhysicsWorld *world, MoTechBodyId body, MoTechBodyState *out) {
    int rc = ref_physics_api()->body_state(world, body, out);
    out->resting = 1;
    return rc;
}

static int no_push(MoTechPhysicsWorld *world, MoTechBodyId body, MoTechVec3 impulse,
                   const MoTechVec3 *point) {
    (void)world;
    (void)body;
    (void)impulse;
    (void)point;
    return MOTECH_ERR_FULL;
}

static void test_faults(const MoTechPhysicsApi *api, MoTechPhysicsWorld *world) {
    const MoTechGibThrow thrown = dropped(0);
    MoTechPhysicsApi fake = *api;
    fake.body_impulse = no_push;
    MoTechBodyId id = 7;
    uint64_t before = 0;
    uint64_t after = 1;
    CHECK_EQ(motech_gib_spawn(&fake, world, &thrown, &id), MOTECH_ERR_FULL);
    CHECK_EQ(id, 7u);
    /* the slot is free again: four gibs still fit a world of four */
    MoTechBodyId gibs[4] = {0};
    for (size_t i = 0; i < 4; i++) {
        CHECK_EQ(motech_gib_spawn(api, world, &thrown, &gibs[i]), MOTECH_OK);
    }
    CHECK_EQ(motech_gib_spawn(api, world, &thrown, &id), MOTECH_ERR_FULL);

    size_t count = 4;
    fake = *api;
    fake.body_state = asleep;
    CHECK_EQ(api->state_hash(world, &before), MOTECH_OK);
    CHECK_EQ(motech_gib_cull(&fake, world, &LIMITS, gibs, &count), MOTECH_OK);
    CHECK_EQ(count, 4u); /* sleep culls only when the limits say so */
    CHECK_EQ(api->state_hash(world, &after), MOTECH_OK);
    CHECK_EQ(before, after);
    MoTechGibLimits sleepy = LIMITS;
    sleepy.cull_resting = 1;
    CHECK_EQ(motech_gib_cull(&fake, world, &sleepy, gibs, &count), MOTECH_OK);
    CHECK_EQ(count, 0u);
}

/* One second of flight at a rate: the same bits twice, and the gib leaves the box. */
static void test_rate(const MoTechPhysicsApi *api, uint64_t rate) {
    MoTechPhysicsWorld *worlds[2] = {open_world(api, rate), open_world(api, rate)};
    MoTechBodyId gibs[2] = {0};
    size_t counts[2] = {1, 1};
    MoTechGibThrow thrown = dropped(0);
    thrown.impulse = (MoTechVec3){12, 5, 0};
    for (int w = 0; w < 2; w++) {
        CHECK_EQ(motech_gib_spawn(api, worlds[w], &thrown, &gibs[w]), MOTECH_OK);
    }
    for (uint64_t tick = 0; tick < rate; tick++) {
        for (int w = 0; w < 2; w++) {
            CHECK_EQ(api->step(worlds[w]), MOTECH_OK);
            CHECK_EQ(motech_gib_cull(api, worlds[w], &LIMITS, &gibs[w], &counts[w]), MOTECH_OK);
        }
        uint64_t hashes[2] = {0, 1};
        CHECK_EQ(api->state_hash(worlds[0], &hashes[0]), MOTECH_OK);
        CHECK_EQ(api->state_hash(worlds[1], &hashes[1]), MOTECH_OK);
        CHECK_EQ(hashes[0], hashes[1]);
    }
    CHECK_EQ(counts[0], 0u); /* 12 units per second passes the face at 10 */
    CHECK_EQ(counts[1], 0u);
    api->world_destroy(worlds[0]);
    api->world_destroy(worlds[1]);
}

int main(void) {
    test_begin();
    const MoTechPhysicsApi *api = ref_physics_api();
    MoTechPhysicsWorld *world = open_world(api, 4);
    test_spawn_refusals(api, world);
    test_cull_refusals(api, world);
    test_hostile(api, world);
    test_faces(api, world);
    test_cull(api, world);
    api->world_destroy(world);
    world = open_world(api, 4);
    test_faults(api, world);
    api->world_destroy(world);
    test_rate(api, 1);
    test_rate(api, 37);
    test_rate(api, 984);
    return test_finish();
}
