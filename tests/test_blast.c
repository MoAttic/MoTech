#include <float.h>

#include "check.h"
#include "motech/physics.h"
#include "motech/ragdoll_anatomy.h"
#include "ref_physics.h"

/*
 * The push of a blast over the reference plugin, which has no contacts. Every body weighs 2, so its
 * speed after one push is half of the impulse.
 */

constexpr float MASS = 2.0f;
constexpr double CLOSE = 1e-5;

static const MoTechPhysicsApi *g_api;

/* No limit of the world touches the pushes of a test. */
static MoTechPhysicsWorld *open_world(void) {
    const MoTechPhysicsConfig config = {.table = MOTECH_TABLE_HEADER(MoTechPhysicsConfig),
                                        .tick_rate = {60, MOTECH_NS_PER_SECOND},
                                        .max_bodies = 32,
                                        .max_ragdolls = 2,
                                        .threads = 1,
                                        .max_speed = 1e6f,
                                        .max_spin = 25,
                                        .max_kick = 1e6f,
                                        .rest_speed = 0.05f,
                                        .rest_seconds = 0.5f,
                                        .state_bytes = 1 << 20,
                                        .collision_steps = 1};
    MoTechPhysicsWorld *world = nullptr;
    CHECK_EQ(g_api->world_create(g_api->self, &config, &world), MOTECH_OK);
    return world;
}

static MoTechBodyDesc ball(MoTechVec3 at) {
    return (MoTechBodyDesc){.shape = MOTECH_SHAPE_SPHERE,
                            .motion = MOTECH_MOTION_FREE,
                            .size = {0.1f, 0, 0},
                            .position = at,
                            .rotation = {0, 0, 0, 1},
                            .mass = MASS,
                            .group = 1,
                            .mask = 1};
}

static MoTechBodyId add(MoTechPhysicsWorld *world, MoTechVec3 at) {
    const MoTechBodyDesc desc = ball(at);
    MoTechBodyId id = 0;
    CHECK_EQ(g_api->body_create(world, &desc, &id), MOTECH_OK);
    return id;
}

/* A push of 100 at the origin that ends 10 away, straight out and without a limit in reach. */
static MoTechBlast plain(void) {
    return (MoTechBlast){.up = {0, 1, 0}, .radius = 10, .impulse = 100, .max_impulse = 1000};
}

/* The impulse that one blast gives to a body at a place, and how many it reached. */
static MoTechVec3 push_at(const MoTechBlast *blast, MoTechVec3 at, int reached) {
    MoTechPhysicsWorld *world = open_world();
    const MoTechBodyId id = add(world, at);
    MoTechBodyState state = {0};
    CHECK_EQ(motech_physics_blast_impulse(g_api, world, blast, &id, 1), reached);
    CHECK_EQ(g_api->body_state(world, id, &state), MOTECH_OK);
    g_api->world_destroy(world);
    return motech_vec3_scale(state.velocity, MASS);
}

static void check_push(const MoTechBlast *blast, MoTechVec3 at, MoTechVec3 want) {
    const MoTechVec3 got = push_at(blast, at, 1);
    CHECK_NEAR(got.x, want.x, 1e-4);
    CHECK_NEAR(got.y, want.y, 1e-4);
    CHECK_NEAR(got.z, want.z, 1e-4);
}

/* The push points away, falls evenly with the distance and ends at the radius. */
static void test_falloff(void) {
    const MoTechBlast blast = plain();
    check_push(&blast, motech_vec3(1, 0, 0), motech_vec3(90, 0, 0));
    check_push(&blast, motech_vec3(0, 0, -5), motech_vec3(0, 0, -50));
    check_push(&blast, motech_vec3(0, -9, 0), motech_vec3(0, -10, 0));
    check_push(&blast, motech_vec3(3, 4, 0), motech_vec3(30, 40, 0));
    check_push(&blast, motech_vec3(0, 0, 0), motech_vec3(0, 100, 0)); /* on the center: up */
    check_push(&blast, motech_vec3(FLT_TRUE_MIN, 0, 0), motech_vec3(100, 0, 0));
    static const float outside[] = {10.0f, 10.001f, 1e30f, FLT_MAX};
    for (size_t i = 0; i < sizeof outside / sizeof outside[0]; i++) {
        const MoTechVec3 none = push_at(&blast, motech_vec3(outside[i], 0, 0), 0);
        CHECK(none.x == 0.0f && none.y == 0.0f && none.z == 0.0f);
    }
    float last = FLT_MAX;
    for (int32_t i = 1; i < 10; i++) { /* never stronger farther out */
        const float now = push_at(&blast, motech_vec3((float)i, 0, 0), 1).x;
        CHECK(now < last);
        last = now;
    }
    MoTechBlast moved = blast;
    moved.center = motech_vec3(100, -20, 7);
    check_push(&moved, motech_vec3(100, -20, 12), motech_vec3(0, 0, 50));
}

/* The lift adds its share along any up, also for a body level with the blast or below it. */
static void test_lift(void) {
    MoTechBlast blast = plain();
    blast.lift = 0.5f;
    check_push(&blast, motech_vec3(5, 0, 0), motech_vec3(50, 25, 0));
    check_push(&blast, motech_vec3(0, -5, 0), motech_vec3(0, -25, 0));
    check_push(&blast, motech_vec3(0, 0, 0), motech_vec3(0, 150, 0));
    blast.lift = 1.0f;
    check_push(&blast, motech_vec3(0, -5, 0), motech_vec3(0, 0, 0)); /* both cancel out */
    blast.up = motech_vec3(0, 0, 1);                                 /* a title with z up */
    check_push(&blast, motech_vec3(5, 0, 0), motech_vec3(50, 0, 50));
}

/* The limit holds the whole push, with its lift, and keeps the direction. */
static void test_limit(void) {
    MoTechBlast blast = plain();
    blast.max_impulse = 20;
    check_push(&blast, motech_vec3(1, 0, 0), motech_vec3(20, 0, 0));
    check_push(&blast, motech_vec3(3, 4, 0), motech_vec3(12, 16, 0));
    check_push(&blast, motech_vec3(9, 0, 0), motech_vec3(10, 0, 0)); /* weaker than the limit */
    blast.lift = 1.0f;
    check_push(&blast, motech_vec3(5, 0, 0), motech_vec3(14.142136f, 14.142136f, 0));
    /* a push whose square leaves the float range still has its direction */
    blast.impulse = 1e30f;
    blast.lift = 0.0f;
    check_push(&blast, motech_vec3(3, 4, 0), motech_vec3(12, 16, 0));
}

/* Bones are pushed like any body, each from its own place, and those out of reach stay still. */
static void test_ragdoll(void) {
    MoTechPhysicsWorld *world = open_world();
    static const char *const names[] = {"hips", "chest", "hand"};
    MoTechRagdollJoint joints[3];
    for (int32_t i = 0; i < 3; i++) {
        joints[i] = (MoTechRagdollJoint){.bone = names[i],
                                         .parent = i - 1,
                                         .body = ball(motech_vec3((float)i * 5.0f + 2.0f, 0, 0))};
        const MoTechJointPlace place = {.anatomy = MOTECH_ANATOMY_SPINE,
                                        .parent = {{0, 0, 0}, {0, 0, 0, 1}},
                                        .child = {{5, 0, 0}, {0, 0, 0, 1}},
                                        .pivot = {2.5f, 0, 0},
                                        .bone = {1, 0, 0},
                                        .along = {1, 0, 0},
                                        .bend = {0, 1, 0},
                                        .out = {0, 0, 1}};
        CHECK_EQ(motech_joint_bind(&place, &joints[i]), MOTECH_OK);
    }
    const MoTechRagdollDesc desc = {joints, 3};
    MoTechRagdollId doll = 0;
    CHECK_EQ(g_api->ragdoll_create(world, &desc, &doll), MOTECH_OK);
    MoTechBodyId list[4] = {0};
    for (size_t i = 0; i < 3; i++) {
        CHECK_EQ(g_api->ragdoll_bone(world, doll, names[i], &list[i]), MOTECH_OK);
    }
    list[3] = add(world, motech_vec3(0, 5, 0));
    const MoTechBlast blast = plain();
    CHECK_EQ(motech_physics_blast_impulse(g_api, world, &blast, list, 4), 3);
    static const float speeds[] = {40, 15, 0}; /* at 2, 7 and 12 */
    for (size_t i = 0; i < 3; i++) {
        MoTechBodyState state = {0};
        CHECK_EQ(g_api->body_state(world, list[i], &state), MOTECH_OK);
        CHECK_NEAR(state.velocity.x, speeds[i], CLOSE);
        CHECK_EQ(state.velocity.y, 0.0f);
    }
    g_api->world_destroy(world);
}

static uint64_t hash_of(MoTechPhysicsWorld *world) {
    uint64_t hash = 0;
    CHECK_EQ(g_api->state_hash(world, &hash), MOTECH_OK);
    return hash;
}

/* Two equal worlds stay equal, and a restored one takes the same blast to the same bits. */
static void test_equal_bits(void) {
    static uint8_t block[1 << 20]; /* the state_bytes of the world */
    MoTechPhysicsWorld *worlds[2] = {open_world(), open_world()};
    MoTechBodyId list[8];
    for (size_t w = 0; w < 2; w++) {
        for (int32_t i = 0; i < 8; i++) {
            list[i] = add(worlds[w], motech_vec3((float)i * 0.37f - 1.0f, (float)(i % 3) * 0.9f,
                                                 (float)(i % 5) * -0.7f));
        }
    }
    MoTechBlast blast = plain();
    blast.lift = 0.3f;
    size_t size = 0;
    CHECK_EQ(g_api->state_save(worlds[0], block, sizeof block, &size), MOTECH_OK);
    CHECK_EQ(motech_physics_blast_impulse(g_api, worlds[0], &blast, list, 8), 8);
    CHECK_EQ(motech_physics_blast_impulse(g_api, worlds[1], &blast, list, 8), 8);
    const uint64_t once = hash_of(worlds[0]);
    CHECK_EQ(once, hash_of(worlds[1]));
    CHECK_EQ(g_api->state_restore(worlds[0], block, size), MOTECH_OK);
    CHECK(hash_of(worlds[0]) != once);
    CHECK_EQ(motech_physics_blast_impulse(g_api, worlds[0], &blast, list, 8), 8);
    CHECK_EQ(hash_of(worlds[0]), once);
    g_api->world_destroy(worlds[0]);
    g_api->world_destroy(worlds[1]);
}

/* A refused blast changes no body, also when only the last id of the list is dead. */
static void test_refusals(void) {
    MoTechPhysicsWorld *world = open_world();
    const MoTechBlast good = plain();
    MoTechBodyId list[3] = {add(world, motech_vec3(1, 0, 0)), add(world, motech_vec3(2, 0, 0)),
                            999};
    const uint64_t before = hash_of(world);
    CHECK_EQ(motech_physics_blast_impulse(g_api, world, &good, list, 3), MOTECH_ERR_NOT_FOUND);
    static const float broken[] = {NAN, INFINITY, -INFINITY, -1.0f};
    for (size_t i = 0; i < sizeof broken / sizeof broken[0]; i++) {
        for (size_t field = 0; field < 7; field++) {
            MoTechBlast bad = good;
            float *const fields[] = {&bad.radius,   &bad.impulse, &bad.lift, &bad.max_impulse,
                                     &bad.center.x, &bad.up.x,    &bad.up.z};
            if (field == 4 && broken[i] == -1.0f) {
                continue; /* a center may lie below 0 */
            }
            *fields[field] = broken[i];
            CHECK_EQ(motech_physics_blast_impulse(g_api, world, &bad, list, 2), MOTECH_ERR_INVALID);
        }
    }
    MoTechBlast bad = good;
    bad.radius = 0;
    CHECK_EQ(motech_physics_blast_impulse(g_api, world, &bad, list, 2), MOTECH_ERR_INVALID);
    bad = good;
    bad.up = motech_vec3(0, 0, 0);
    CHECK_EQ(motech_physics_blast_impulse(g_api, world, &bad, list, 2), MOTECH_ERR_INVALID);
    bad = good;
    bad.impulse = FLT_MAX;
    bad.lift = 1.0f; /* the lifted push would not be finite */
    CHECK_EQ(motech_physics_blast_impulse(g_api, world, &bad, list, 2), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_physics_blast_impulse(nullptr, world, &good, list, 2), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_physics_blast_impulse(g_api, nullptr, &good, list, 2), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_physics_blast_impulse(g_api, world, nullptr, list, 2), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_physics_blast_impulse(g_api, world, &good, nullptr, 2), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_physics_blast_impulse(g_api, world, &good, list, 32769), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_physics_blast_impulse(g_api, world, &good, nullptr, 0), 0);
    MoTechPhysicsApi empty = *g_api;
    empty.body_state = nullptr;
    CHECK_EQ(motech_physics_blast_impulse(&empty, world, &good, list, 2), MOTECH_ERR_INVALID);
    CHECK_EQ(hash_of(world), before);

    MoTechBodyDesc wall = ball(motech_vec3(0, 0, 3));
    wall.motion = MOTECH_MOTION_FIXED;
    wall.mass = 0;
    CHECK_EQ(g_api->body_create(world, &wall, &list[2]), MOTECH_OK);
    CHECK_EQ(motech_physics_blast_impulse(g_api, world, &good, &list[2], 1), MOTECH_ERR_INVALID);
    g_api->world_destroy(world);
}

int main(void) {
    test_begin();
    g_api = ref_physics_api();
    test_falloff();
    test_lift();
    test_limit();
    test_ragdoll();
    test_equal_bits();
    test_refusals();
    return test_finish();
}
