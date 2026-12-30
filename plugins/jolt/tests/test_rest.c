#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#include "motech_jolt.h"
#include "people.h"

/*
 * A world with room for thousands of bodies and a few that sleep. The plugin keeps lists of the
 * level and of the moved bodies and leaves a ragdoll at rest alone. A world that a state builds
 * anew has none of that yet, so it plays beside the first one and must keep the same bits.
 */

constexpr uint32_t THREADS = 4;
constexpr uint32_t ROOM = 4096;
constexpr size_t STATE_BYTES = 1048576;
constexpr int SETTLED = 400; /* ticks after which the person sleeps */

static int g_failures;
static int g_checks;
static const MoTechPhysicsApi *g_api;

#define CHECK(cond)                                                                                \
    do {                                                                                           \
        g_checks++;                                                                                \
        if (!(cond)) {                                                                             \
            (void)fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond);         \
            g_failures++;                                                                          \
        }                                                                                          \
    } while (0)

static MoTechPhysicsWorld *open_world(uint32_t threads) {
    const MoTechPhysicsConfig config = {.table = MOTECH_TABLE_HEADER(MoTechPhysicsConfig),
                                        .tick_rate = {60, MOTECH_NS_PER_SECOND},
                                        .gravity = {0, -9.81f, 0},
                                        .max_bodies = ROOM,
                                        .max_ragdolls = 4,
                                        .threads = threads,
                                        .max_speed = 25,
                                        .max_spin = 25,
                                        .max_kick = 15,
                                        .rest_speed = 0.05f,
                                        .rest_seconds = 0.5f,
                                        .state_bytes = STATE_BYTES,
                                        .collision_steps = 1};
    MoTechPhysicsWorld *world = nullptr;
    CHECK(g_api->world_create(g_api->self, &config, &world) == MOTECH_OK);
    if (!world || !people_add_level(g_api, world)) {
        exit(1);
    }
    return world;
}

static uint64_t hash_of(MoTechPhysicsWorld *world) {
    uint64_t hash = 0;
    CHECK(g_api->state_hash(world, &hash) == MOTECH_OK);
    return hash;
}

static MoTechBodyState state_of(MoTechPhysicsWorld *world, MoTechBodyId id) {
    MoTechBodyState state = {0};
    CHECK(g_api->body_state(world, id, &state) == MOTECH_OK);
    return state;
}

/* Brings the second world to the tick of the first. */
static void copy_world(MoTechPhysicsWorld *from, MoTechPhysicsWorld *to) {
    static uint8_t state[STATE_BYTES];
    size_t size = 0;
    CHECK(g_api->state_save(from, state, sizeof state, &size) == MOTECH_OK);
    CHECK(g_api->state_restore(to, state, size) == MOTECH_OK);
    CHECK(hash_of(from) == hash_of(to));
}

/* Plays both worlds and compares them after every tick. */
static void play_both(MoTechPhysicsWorld *a, MoTechPhysicsWorld *b, int ticks) {
    for (int i = 0; i < ticks; i++) {
        CHECK(g_api->step(a) == MOTECH_OK);
        CHECK(g_api->step(b) == MOTECH_OK);
        CHECK(hash_of(a) == hash_of(b));
    }
}

/* A person that stiff motors hold and that sleeps on the floor. */
static MoTechRagdollId lay_person(MoTechPhysicsWorld *world, MoTechBodyId bones[BONES]) {
    MoTechRagdollJoint joints[BONES];
    MoTechQuat targets[BONES];
    float strengths[BONES];
    const MoTechRagdollDesc desc = {joints, BONES};
    MoTechRagdollId id = 0;
    CHECK(people_make(joints, motech_vec3(3, 0.1f, 3), motech_vec3(0.5f, 0, 2)));
    CHECK(g_api->ragdoll_create(world, &desc, &id) == MOTECH_OK);
    for (size_t i = 0; i < BONES; i++) {
        targets[i] = motech_quat_identity();
        strengths[i] = 0.2f;
        CHECK(g_api->ragdoll_bone(world, id, PERSON[i].name, &bones[i]) == MOTECH_OK);
        if (i > 0) {
            const MoTechQuat up = joints[PERSON[i].parent].body.rotation;
            targets[i] = motech_quat_normalize(
                motech_quat_mul(motech_quat_inverse(up), joints[i].body.rotation));
        }
    }
    const MoTechRagdollDrive drive = {targets, strengths, BONES, 4.0f, 1.0f, 60.0f};
    CHECK(g_api->ragdoll_drive(world, id, &drive) == MOTECH_OK);
    for (int i = 0; i < SETTLED; i++) {
        CHECK(g_api->step(world) == MOTECH_OK);
    }
    for (size_t i = 0; i < BONES; i++) {
        CHECK(state_of(world, bones[i]).resting == 1);
    }
    return id;
}

/* A sleeping person keeps its bits, and a bone that is torn away while it sleeps makes the motors
 * limp before the push that wakes it. */
static void test_torn_asleep(uint32_t threads) {
    MoTechPhysicsWorld *world = open_world(threads);
    MoTechPhysicsWorld *twin = open_world(1);
    MoTechBodyId bones[BONES];
    (void)lay_person(world, bones);
    const uint64_t still = hash_of(world);
    copy_world(world, twin);
    play_both(world, twin, 10);
    CHECK(hash_of(world) == still);
    MoTechBodyState hand = state_of(world, bones[4]);
    hand.position.x += 3.0f;
    hand.resting = 1;
    CHECK(g_api->body_set_state(world, bones[4], &hand) == MOTECH_OK);
    copy_world(world, twin); /* the twin finds the torn joint in the state alone */
    play_both(world, twin, 3);
    CHECK(state_of(world, bones[4]).resting == 1);
    for (int i = 0; i < 2; i++) {
        MoTechPhysicsWorld *one = i == 0 ? world : twin;
        CHECK(g_api->body_impulse(one, bones[0], motech_vec3(0, 20, 0), nullptr) == MOTECH_OK);
    }
    play_both(world, twin, 30);
    g_api->world_destroy(twin);
    g_api->world_destroy(world);
}

/* A lift that comes after the first step carries a crate and stops with each tick that does not
 * move it. Another takes its place in the slots, and a restore brings the first one back. */
static void test_level_changes(uint32_t threads) {
    MoTechPhysicsWorld *world = open_world(threads);
    MoTechPhysicsWorld *twin = open_world(1);
    static uint8_t early[STATE_BYTES];
    size_t size = 0;
    CHECK(g_api->step(world) == MOTECH_OK);
    const MoTechBodyDesc lift = {.shape = MOTECH_SHAPE_BOX,
                                 .motion = MOTECH_MOTION_MOVED,
                                 .size = {0.5f, 0.1f, 0.5f},
                                 .position = {-4, 1, 0},
                                 .rotation = {0, 0, 0, 1},
                                 .friction = 0.8f,
                                 .group = 1,
                                 .mask = 1};
    MoTechBodyId id = 0;
    CHECK(g_api->body_create(world, &lift, &id) == MOTECH_OK);
    CHECK(g_api->state_save(world, early, sizeof early, &size) == MOTECH_OK);
    MoTechPose place = {{-4, 1.1f, 0}, {0, 0, 0, 1}};
    CHECK(g_api->body_move(world, id, &place) == MOTECH_OK);
    copy_world(world, twin);
    play_both(world, twin, 1);
    MoTechBodyState now = state_of(world, id);
    CHECK(fabsf(now.position.y - 1.1f) < 1.0e-4f && now.velocity.y == 0.0f);
    play_both(world, twin, 2);
    CHECK(state_of(world, id).position.y == now.position.y);
    /* the next one has the slot of the first and is part of the level at once */
    CHECK(g_api->body_destroy(world, id) == MOTECH_OK);
    CHECK(g_api->step(world) == MOTECH_OK);
    MoTechBodyId next = 0;
    CHECK(g_api->body_create(world, &lift, &next) == MOTECH_OK && next != id);
    CHECK(g_api->body_move(world, next, &place) == MOTECH_OK);
    CHECK(g_api->step(world) == MOTECH_OK);
    now = state_of(world, next);
    CHECK(fabsf(now.position.y - 1.1f) < 1.0e-4f && now.velocity.y == 0.0f);
    /* back to the first */
    CHECK(g_api->state_restore(world, early, size) == MOTECH_OK);
    CHECK(g_api->state_restore(twin, early, size) == MOTECH_OK);
    CHECK(g_api->body_move(world, id, &place) == MOTECH_OK);
    CHECK(g_api->body_move(twin, id, &place) == MOTECH_OK);
    play_both(world, twin, 3);
    now = state_of(world, id);
    CHECK(fabsf(now.position.y - 1.1f) < 1.0e-4f && now.velocity.y == 0.0f);
    g_api->world_destroy(twin);
    g_api->world_destroy(world);
}

/* A person thrown at a wall that a restore brings back. The joints of the first world and of one
 * that never saw the wall leave turned bones on the same side of it. */
static void test_wall_comes_back(uint32_t threads) {
    MoTechPhysicsWorld *world = open_world(threads);
    MoTechPhysicsWorld *twin = open_world(1);
    static uint8_t early[STATE_BYTES];
    size_t size = 0;
    const MoTechBodyDesc wall = {.shape = MOTECH_SHAPE_BOX,
                                 .motion = MOTECH_MOTION_FIXED,
                                 .size = {2, 2, 0.1f},
                                 .position = {4, 2, 5},
                                 .rotation = {0, 0, 0, 1},
                                 .friction = 0.5f,
                                 .group = 1,
                                 .mask = 1};
    MoTechBodyId id = 0;
    CHECK(g_api->body_create(world, &wall, &id) == MOTECH_OK);
    MoTechRagdollJoint joints[BONES];
    const MoTechRagdollDesc desc = {joints, BONES};
    MoTechRagdollId doll = 0;
    CHECK(people_make(joints, motech_vec3(4, 0.3f, 4.2f), motech_vec3(0, 0, 9)));
    CHECK(g_api->ragdoll_create(world, &desc, &doll) == MOTECH_OK);
    CHECK(g_api->state_save(world, early, sizeof early, &size) == MOTECH_OK);
    CHECK(g_api->body_destroy(world, id) == MOTECH_OK);
    for (int i = 0; i < 10; i++) {
        CHECK(g_api->step(world) == MOTECH_OK);
    }
    CHECK(g_api->state_restore(world, early, size) == MOTECH_OK);
    CHECK(g_api->state_restore(twin, early, size) == MOTECH_OK);
    play_both(world, twin, 40);
    MoTechBodyId hips = 0;
    CHECK(g_api->ragdoll_bone(world, doll, "hips", &hips) == MOTECH_OK);
    CHECK(state_of(world, hips).position.z < 5.0f);
    g_api->world_destroy(twin);
    g_api->world_destroy(world);
}

/* Prints the CPU time of a test, so the 100 ms budget of each has a number. */
static void timed(const char *name, void (*test)(uint32_t threads), uint32_t threads) {
    const clock_t before = clock();
    test(threads);
    (void)printf("%s on %u threads: %.0f ms of CPU\n", name, threads,
                 (double)(clock() - before) * 1000 / CLOCKS_PER_SEC);
}

int main(void) {
    MoTechJolt *plugin = nullptr;
    CHECK(motech_jolt_create(&plugin) == MOTECH_OK);
    g_api = motech_jolt_api(plugin);
    if (!g_api) {
        return 1;
    }
    static const uint32_t counts[] = {1, THREADS};
    for (size_t i = 0; i < 2; i++) {
        timed("torn asleep", test_torn_asleep, counts[i]);
        timed("level changes", test_level_changes, counts[i]);
        timed("wall comes back", test_wall_comes_back, counts[i]);
    }
    motech_jolt_destroy(plugin);
    (void)printf("test_rest: %d checks, %d failed\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
