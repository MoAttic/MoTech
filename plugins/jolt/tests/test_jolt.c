#include <inttypes.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "motech/conformance.h"
#include "motech/conformance_proof.h"
#include "motech/gib.h"
#include "motech_jolt.h"

/*
 * The plugin passes the contract checks, a pile of ten people settles within the limits, and a
 * rollback across several deaths gives the same bits. The hash at the end is the same on every
 * processor, so an x86 run and an arm64 run compare against one number.
 */

constexpr uint64_t PILE_HASH = 0x9d46ad5fcc02f96c;
constexpr uint64_t PROOF_HASH = 0x0377a561483c4e15;
constexpr uint32_t THREADS = 4;
constexpr uint32_t PROOF_BACK = 8;
constexpr int RATE = 60;
constexpr int PEOPLE = 10;
constexpr size_t BONES = 11;
constexpr size_t STATE_BYTES = 1048576;
constexpr float MAX_SPEED = 25.0f;
constexpr float DEGREE = 0.01745329252f;

static int g_failures;
static int g_checks;

#define CHECK(cond)                                                                                \
    do {                                                                                           \
        g_checks++;                                                                                \
        if (!(cond)) {                                                                             \
            (void)fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond);         \
            g_failures++;                                                                          \
        }                                                                                          \
    } while (0)

static const MoTechPhysicsApi *g_api;

/* A rotation whose x axis is `x` and whose y axis is `y`. Both are unit and perpendicular. */
static MoTechQuat basis(MoTechVec3 x, MoTechVec3 y) {
    MoTechVec3 z = motech_vec3_cross(x, y);
    float trace = x.x + y.y + z.z;
    if (trace > 0.0f) {
        return motech_quat_normalize(motech_quat(y.z - z.y, z.x - x.z, x.y - y.x, trace + 1.0f));
    }
    if (x.x > y.y && x.x > z.z) {
        return motech_quat_normalize(
            motech_quat(1.0f + x.x - y.y - z.z, y.x + x.y, z.x + x.z, y.z - z.y));
    }
    if (y.y > z.z) {
        return motech_quat_normalize(
            motech_quat(y.x + x.y, 1.0f + y.y - x.x - z.z, z.y + y.z, z.x - x.z));
    }
    return motech_quat_normalize(
        motech_quat(z.x + x.z, z.y + y.z, 1.0f + z.z - x.x - y.y, x.y - y.x));
}

/* A unit vector perpendicular to `axis`. */
static MoTechVec3 beside(MoTechVec3 axis) {
    MoTechVec3 pick = fabsf(axis.y) > 0.9f ? motech_vec3(1, 0, 0) : motech_vec3(0, 1, 0);
    float along = motech_vec3_dot(pick, axis);
    return motech_vec3_normalize(motech_vec3_sub(pick, motech_vec3_scale(axis, along)));
}

/* One limb as a capsule between two points. */
typedef struct Limb {
    const char *name;
    int32_t parent;
    MoTechVec3 from;
    MoTechVec3 to;
    float radius;
    float mass;
    MoTechVec3 anchor;
    MoTechVec3 axis;
    uint32_t kind;
    float swing;
    float low;
    float high;
} Limb;

/* 11 capsules and 73 kg, standing, x to the side, y up. */
static const Limb PERSON[BONES] = {
    {"hips", -1, {-0.07f, 1, 0}, {0.07f, 1, 0}, 0.13f, 12, {0, 0, 0}, {0, 0, 0}, 0, 0, 0, 0},
    {"chest",
     0,
     {0, 1.22f, 0},
     {0, 1.42f, 0},
     0.15f,
     22,
     {0, 1.12f, 0},
     {0, 1, 0},
     MOTECH_JOINT_BALL,
     30,
     -20,
     20},
    {"head",
     1,
     {0, 1.62f, 0},
     {0, 1.7f, 0},
     0.1f,
     5.5f,
     {0, 1.54f, 0},
     {0, 1, 0},
     MOTECH_JOINT_BALL,
     40,
     -40,
     40},
    {"arm_l",
     1,
     {0.24f, 1.42f, 0},
     {0.44f, 1.42f, 0},
     0.05f,
     5.5f,
     {0.2f, 1.42f, 0},
     {1, 0, 0},
     MOTECH_JOINT_BALL,
     80,
     -45,
     45},
    {"hand_l",
     3,
     {0.52f, 1.42f, 0},
     {0.8f, 1.42f, 0},
     0.045f,
     2,
     {0.48f, 1.42f, 0},
     {0, 1, 0},
     MOTECH_JOINT_HINGE,
     0,
     -140,
     0},
    {"arm_r",
     1,
     {-0.24f, 1.42f, 0},
     {-0.44f, 1.42f, 0},
     0.05f,
     5.5f,
     {-0.2f, 1.42f, 0},
     {-1, 0, 0},
     MOTECH_JOINT_BALL,
     80,
     -45,
     45},
    {"hand_r",
     5,
     {-0.52f, 1.42f, 0},
     {-0.8f, 1.42f, 0},
     0.045f,
     2,
     {-0.48f, 1.42f, 0},
     {0, 1, 0},
     MOTECH_JOINT_HINGE,
     0,
     0,
     140},
    {"leg_l",
     0,
     {0.09f, 0.87f, 0},
     {0.09f, 0.55f, 0},
     0.075f,
     8,
     {0.09f, 0.92f, 0},
     {0, -1, 0},
     MOTECH_JOINT_BALL,
     60,
     -20,
     20},
    {"foot_l",
     7,
     {0.09f, 0.45f, 0},
     {0.09f, 0.08f, 0},
     0.06f,
     4.5f,
     {0.09f, 0.5f, 0},
     {1, 0, 0},
     MOTECH_JOINT_HINGE,
     0,
     0,
     140},
    {"leg_r",
     0,
     {-0.09f, 0.87f, 0},
     {-0.09f, 0.55f, 0},
     0.075f,
     8,
     {-0.09f, 0.92f, 0},
     {0, -1, 0},
     MOTECH_JOINT_BALL,
     60,
     -20,
     20},
    {"foot_r",
     9,
     {-0.09f, 0.45f, 0},
     {-0.09f, 0.08f, 0},
     0.06f,
     4.5f,
     {-0.09f, 0.5f, 0},
     {1, 0, 0},
     MOTECH_JOINT_HINGE,
     0,
     0,
     140},
};

/* A joint frame in the space of a body. */
static MoTechPose frame_in(const MoTechBodyDesc *body, MoTechVec3 anchor, MoTechQuat turn) {
    MoTechQuat back = motech_quat_inverse(body->rotation);
    return (MoTechPose){motech_quat_rotate(back, motech_vec3_sub(anchor, body->position)),
                        motech_quat_normalize(motech_quat_mul(back, turn))};
}

/* A person whose feet stand at `at`, falling with `velocity`. */
static void make_person(MoTechRagdollJoint out[BONES], MoTechVec3 at, MoTechVec3 velocity) {
    for (size_t i = 0; i < BONES; i++) {
        const Limb *limb = &PERSON[i];
        MoTechVec3 along = motech_vec3_sub(limb->to, limb->from);
        MoTechVec3 up = motech_vec3_normalize(along);
        MoTechVec3 middle = motech_vec3_scale(motech_vec3_add(limb->from, limb->to), 0.5f);
        out[i] = (MoTechRagdollJoint){
            .bone = limb->name,
            .parent = limb->parent,
            .kind = limb->kind,
            .swing = limb->swing * DEGREE,
            .twist_min = limb->low * DEGREE,
            .twist_max = limb->high * DEGREE,
            .friction_torque = 3.0f,
            .body = {.shape = MOTECH_SHAPE_CAPSULE,
                     .motion = MOTECH_MOTION_FREE,
                     .size = {limb->radius, motech_vec3_length(along) / 2, 0},
                     .position = middle,
                     .rotation = basis(beside(up), up),
                     .velocity = velocity,
                     .mass = limb->mass,
                     .friction = 0.5f,
                     .damping = 0.1f,
                     .spin_damping = 1.0f,
                     .group = 1,
                     .mask = 1,
                     .fast = 1},
        };
        if (limb->parent >= 0) {
            MoTechQuat frame = basis(limb->axis, beside(limb->axis));
            out[i].parent_frame = frame_in(&out[limb->parent].body, limb->anchor, frame);
            out[i].child_frame = frame_in(&out[i].body, limb->anchor, frame);
        }
    }
    for (size_t i = 0; i < BONES; i++) {
        out[i].body.position = motech_vec3_add(out[i].body.position, at);
    }
}

/* The largest gap of a joint of a person. */
static float gap_of(const MoTechRagdollJoint joints[BONES], const MoTechPose pose[BONES]) {
    float worst = 0.0f;
    for (size_t i = 1; i < BONES; i++) {
        const MoTechPose *up = &pose[joints[i].parent];
        MoTechVec3 a = motech_vec3_add(
            up->position, motech_quat_rotate(up->rotation, joints[i].parent_frame.position));
        MoTechVec3 b = motech_vec3_add(
            pose[i].position, motech_quat_rotate(pose[i].rotation, joints[i].child_frame.position));
        worst = fmaxf(worst, motech_vec3_length(motech_vec3_sub(a, b)));
    }
    return worst;
}

static MoTechPhysicsWorld *open_world_at(uint32_t threads, uint64_t rate) {
    MoTechPhysicsConfig config = {.table = MOTECH_TABLE_HEADER(MoTechPhysicsConfig),
                                  .tick_rate = {rate, MOTECH_NS_PER_SECOND},
                                  .gravity = {0, -9.81f, 0},
                                  .max_bodies = 256,
                                  .max_ragdolls = PEOPLE + 2,
                                  .threads = threads,
                                  .max_speed = MAX_SPEED,
                                  .max_spin = 25,
                                  .max_kick = 15,
                                  .rest_speed = 0.05f,
                                  .rest_seconds = 0.5f,
                                  .state_bytes = STATE_BYTES};
    MoTechPhysicsWorld *world = nullptr;
    CHECK(g_api->world_create(g_api->self, &config, &world) == MOTECH_OK);
    if (!world) {
        exit(1);
    }
    return world;
}

static MoTechPhysicsWorld *open_world(uint32_t threads) {
    return open_world_at(threads, RATE);
}

/* A floor of 20 by 20 metres in one metre squares, and a step in the middle. */
static void add_level(MoTechPhysicsWorld *world) {
    constexpr uint32_t SIDE = 20;
    constexpr uint32_t ROW = SIDE + 1;
    constexpr float HALF = 10.0f;
    static MoTechVec3 corners[ROW * ROW];
    static uint32_t indices[SIDE * SIDE * 6];
    static uint16_t surfaces[SIDE * SIDE * 2];
    for (uint32_t i = 0; i < ROW * ROW; i++) {
        uint32_t row = i / ROW;
        corners[i] = motech_vec3((float)(i % ROW) - HALF, 0, (float)row - HALF);
    }
    uint32_t n = 0;
    for (uint32_t i = 0; i < SIDE * SIDE; i++) {
        uint32_t a = i / SIDE * ROW + i % SIDE;
        const uint32_t square[] = {a, a + ROW, a + 1, a + 1, a + ROW, a + ROW + 1};
        memcpy(&indices[n], square, sizeof(square));
        n += 6;
    }
    MoTechLevelMesh mesh = {corners, indices, surfaces, ROW * ROW, SIDE * SIDE * 2};
    MoTechMeshId id = 0;
    CHECK(g_api->mesh_create(world, &mesh, &id) == MOTECH_OK);
    MoTechBodyDesc floor = {.shape = MOTECH_SHAPE_MESH,
                            .motion = MOTECH_MOTION_FIXED,
                            .mesh = id,
                            .rotation = {0, 0, 0, 1},
                            .friction = 0.5f,
                            .group = 1,
                            .mask = 1};
    MoTechBodyId body = 0;
    CHECK(g_api->body_create(world, &floor, &body) == MOTECH_OK);
    MoTechBodyDesc step = floor;
    step.shape = MOTECH_SHAPE_BOX;
    step.mesh = 0;
    step.size = motech_vec3(0.5f, 0.15f, 0.5f);
    step.position = motech_vec3(0.4f, 0.15f, 0);
    CHECK(g_api->body_create(world, &step, &body) == MOTECH_OK);
}

static MoTechRagdollId kill(MoTechPhysicsWorld *world, int who, MoTechRagdollJoint out[BONES]) {
    MoTechVec3 at =
        motech_vec3(0.05f * (float)(who % 3), 0.2f + 0.5f * (float)who, 0.07f * (float)(who % 4));
    make_person(out, at, motech_vec3(0.5f, 0, who % 2 == 0 ? 2.0f : -2.0f));
    MoTechRagdollDesc desc = {out, BONES};
    MoTechRagdollId id = 0;
    CHECK(g_api->ragdoll_create(world, &desc, &id) == MOTECH_OK);
    return id;
}

static uint64_t hash_of(MoTechPhysicsWorld *world) {
    uint64_t hash = 0;
    CHECK(g_api->state_hash(world, &hash) == MOTECH_OK);
    return hash;
}

/* True when every bone of every person sleeps. Also bounds the speed of each bone. */
static bool all_rest(MoTechPhysicsWorld *world, const MoTechRagdollId *people) {
    bool rest = true;
    for (int p = 0; p < PEOPLE; p++) {
        for (size_t i = 0; i < BONES; i++) {
            MoTechBodyId bone = 0;
            MoTechBodyState state = {0};
            CHECK(g_api->ragdoll_bone(world, people[p], PERSON[i].name, &bone) == MOTECH_OK);
            CHECK(g_api->body_state(world, bone, &state) == MOTECH_OK);
            CHECK(motech_vec3_length(state.velocity) <= MAX_SPEED + 0.01f);
            CHECK(state.position.y > 0.0f && state.position.y < 10.0f);
            rest = rest && state.resting == 1;
        }
    }
    return rest;
}

/* Ten people fall on one place. They come to rest, whole and above the floor. */
static void test_pile(uint32_t threads) {
    MoTechPhysicsWorld *world = open_world(threads);
    add_level(world);
    static MoTechRagdollJoint joints[PEOPLE][BONES];
    MoTechRagdollId people[PEOPLE];
    for (int p = 0; p < PEOPLE; p++) {
        people[p] = kill(world, p, joints[p]);
    }
    int rested = -1;
    float gap = 0.0f;
    for (int tick = 0; tick < 12 * RATE && rested < 0; tick++) {
        CHECK(g_api->step(world) == MOTECH_OK);
        rested = all_rest(world, people) ? tick : -1;
        for (int p = 0; p < PEOPLE; p++) {
            MoTechPose pose[BONES];
            CHECK(g_api->ragdoll_pose(world, people[p], pose, BONES) == MOTECH_OK);
            gap = fmaxf(gap, gap_of(joints[p], pose));
        }
    }
    uint8_t *state = malloc(STATE_BYTES);
    size_t size = 0;
    CHECK(state && g_api->state_save(world, state, STATE_BYTES, &size) == MOTECH_OK);
    free(state);
    (void)printf("pile: %u threads, rest after %.2f s, largest gap %.3f m, saved %zu bytes, "
                 "hash %016" PRIx64 "\n",
                 threads, (double)rested / RATE, (double)gap, size, hash_of(world));
    CHECK(rested >= 0);
    CHECK(gap < 0.2f);
    CHECK(hash_of(world) == PILE_HASH);
    g_api->world_destroy(world);
}

/* The deaths and shots of one tick, the same on every pass. */
static void play_tick(MoTechPhysicsWorld *world, int tick) {
    static MoTechRagdollJoint joints[BONES];
    if (tick % 8 == 0 && tick / 8 < PEOPLE) {
        (void)kill(world, tick / 8, joints);
    }
    if (tick % 5 == 0) {
        MoTechRay ray = {{-3, 0.6f, 0.05f}, {1, -0.05f, 0}, 9, 1};
        CHECK(motech_physics_hit_impulse(g_api, world, &ray, 20.0f, nullptr) >= 0);
    }
    if (tick >= 16 && tick % 12 == 0) { /* the second person stiffens and goes limp in turns */
        MoTechQuat targets[BONES];
        float strengths[BONES];
        for (size_t i = 0; i < BONES; i++) {
            targets[i] = motech_quat_identity();
            strengths[i] = tick % 24 == 0 ? 0.0f : 0.5f;
        }
        MoTechRagdollDrive drive = {targets, strengths, BONES, 8.0f, 1.0f, 60.0f + (float)tick};
        CHECK(g_api->ragdoll_drive(world, 2u, &drive) == MOTECH_OK);
    }
    if (tick == 70) {
        CHECK(g_api->ragdoll_destroy(world, (2u << 16) | 1u) == MOTECH_ERR_NOT_FOUND);
        CHECK(g_api->ragdoll_destroy(world, 1u) == MOTECH_OK); /* the first corpse is cleared */
    }
    CHECK(g_api->step(world) == MOTECH_OK);
}

/* Every eighth tick goes back eight ticks and plays them again, as a late command does. The match
 * ends with the bits of a match that never went back, and that one ran on a single thread. */
static void test_rollback(uint32_t threads) {
    constexpr int TICKS = 160;
    constexpr int BACK = 8;
    MoTechPhysicsWorld *straight = open_world(1);
    MoTechPhysicsWorld *jumpy = open_world(threads);
    add_level(straight);
    add_level(jumpy);
    static uint64_t want[TICKS];
    for (int tick = 0; tick < TICKS; tick++) {
        play_tick(straight, tick);
        want[tick] = hash_of(straight);
    }
    uint8_t *state = malloc(STATE_BYTES);
    size_t size = 0;
    int first_wrong = -1;
    for (int start = 0; state && start < TICKS; start += BACK) {
        CHECK(g_api->state_save(jumpy, state, STATE_BYTES, &size) == MOTECH_OK);
        /* a wrong guess: nobody dies, and a crate stands in the way */
        MoTechBodyDesc crate = {.shape = MOTECH_SHAPE_BOX,
                                .motion = MOTECH_MOTION_FREE,
                                .size = {0.3f, 0.3f, 0.3f},
                                .position = {0, 1, 0},
                                .rotation = {0, 0, 0, 1},
                                .mass = 20,
                                .friction = 0.5f,
                                .group = 1,
                                .mask = 1};
        MoTechBodyId id = 0;
        CHECK(g_api->body_create(jumpy, &crate, &id) == MOTECH_OK);
        for (int i = 0; i < BACK; i++) {
            CHECK(g_api->step(jumpy) == MOTECH_OK);
        }
        CHECK(g_api->state_restore(jumpy, state, size) == MOTECH_OK);
        for (int tick = start; tick < start + BACK; tick++) {
            play_tick(jumpy, tick);
            if (hash_of(jumpy) != want[tick] && first_wrong < 0) {
                first_wrong = tick;
            }
        }
    }
    if (first_wrong >= 0) {
        (void)fprintf(stderr, "rollback on %u threads: tick %d differs first\n", threads,
                      first_wrong);
    }
    CHECK(first_wrong < 0);

    /* another machine takes the state into an empty match */
    CHECK(state && g_api->state_save(straight, state, STATE_BYTES, &size) == MOTECH_OK);
    MoTechPhysicsWorld *joined = open_world(threads);
    CHECK(g_api->state_restore(joined, state, size) == MOTECH_ERR_FORMAT); /* no level yet */
    add_level(joined);
    CHECK(g_api->state_restore(joined, state, size) == MOTECH_OK);
    for (int i = 0; i < 2 * RATE; i++) {
        CHECK(g_api->step(straight) == MOTECH_OK && g_api->step(joined) == MOTECH_OK);
    }
    CHECK(hash_of(straight) == hash_of(joined));

    /* no cut of a state is taken */
    for (size_t cut = 0; cut < size; cut += size / 16) {
        CHECK(g_api->state_restore(joined, state, cut) != MOTECH_OK);
    }
    CHECK(hash_of(straight) == hash_of(joined));
    free(state);
    g_api->world_destroy(straight);
    g_api->world_destroy(jumpy);
    g_api->world_destroy(joined);
}

constexpr size_t GIBS = 4;
constexpr uint64_t GIB_SECONDS = 6;

/* One world with a corpse, three gibs that land on the floor and one flung off its edge. */
typedef struct Carnage {
    MoTechPhysicsWorld *world;
    MoTechRagdollJoint joints[BONES];
    MoTechRagdollId corpse;
    MoTechBodyId gibs[GIBS];
    size_t count;
} Carnage;

/* Wide to the sides, so the flung gib goes only when it has fallen below the floor. */
static const MoTechGibLimits IN_LEVEL = {{-40, -1, -40}, {40, 20, 40}, 0};

static void open_carnage(Carnage *c, uint32_t threads, uint64_t rate) {
    static const float at[GIBS] = {-3, -5, -7, 9};
    static const MoTechVec3 push[GIBS] = {{-1, 3, 1}, {0, 4, -1}, {1, 2, 0}, {14, 2, 0}};
    c->world = open_world_at(threads, rate);
    add_level(c->world);
    c->corpse = kill(c->world, 0, c->joints);
    c->count = GIBS;
    for (size_t i = 0; i < GIBS; i++) {
        MoTechGibThrow thrown = {.body = {.shape = MOTECH_SHAPE_BOX,
                                          .motion = MOTECH_MOTION_FREE,
                                          .size = {0.1f, 0.08f, 0.12f},
                                          .position = {at[i], 1, 2},
                                          .rotation = {0, 0, 0, 1},
                                          .mass = 1,
                                          .friction = 0.8f,
                                          .damping = 0.1f,
                                          .spin_damping = 0.5f,
                                          .group = 1,
                                          .mask = 1,
                                          .fast = 1},
                                 .impulse = push[i]};
        CHECK(motech_gib_spawn(g_api, c->world, &thrown, &c->gibs[i]) == MOTECH_OK);
    }
}

static uint64_t carnage_tick(Carnage *c) {
    CHECK(g_api->step(c->world) == MOTECH_OK);
    CHECK(motech_gib_cull(g_api, c->world, &IN_LEVEL, c->gibs, &c->count) == MOTECH_OK);
    return hash_of(c->world);
}

/* At any tick rate the gibs and the corpse give the same bits on one thread and on many, also
 * when a rollback brings a culled gib back. The list of gibs rolls back with the world. */
static void test_carnage(uint64_t rate) {
    static Carnage straight;
    static Carnage jumpy;
    open_carnage(&straight, 1, rate);
    open_carnage(&jumpy, THREADS, rate);
    uint8_t *state = malloc(STATE_BYTES);
    CHECK(state != nullptr);
    if (state == nullptr) {
        exit(1);
    }
    for (uint64_t tick = 0; tick < rate / 2; tick++) {
        CHECK(carnage_tick(&straight) == carnage_tick(&jumpy));
    }
    size_t size = 0;
    CHECK(g_api->state_save(jumpy.world, state, STATE_BYTES, &size) == MOTECH_OK);
    Carnage saved = jumpy;
    CHECK(saved.count == GIBS);
    for (uint64_t tick = 0; tick < rate; tick++) {
        (void)carnage_tick(&jumpy);
    }
    CHECK(jumpy.count == GIBS - 1); /* the flung gib left the level and was culled */
    CHECK(g_api->state_restore(jumpy.world, state, size) == MOTECH_OK);
    jumpy = saved;
    for (uint64_t tick = rate / 2; tick < GIB_SECONDS * rate; tick++) {
        CHECK(carnage_tick(&straight) == carnage_tick(&jumpy));
    }
    CHECK(straight.count == GIBS - 1 && jumpy.count == GIBS - 1);

    for (size_t i = 0; i < straight.count; i++) {
        MoTechBodyState gib = {0};
        CHECK(g_api->body_state(straight.world, straight.gibs[i], &gib) == MOTECH_OK);
        CHECK(gib.resting == 1 && gib.position.y > 0.0f && gib.position.y < 0.5f);
    }
    MoTechPose pose[BONES];
    CHECK(g_api->ragdoll_pose(straight.world, straight.corpse, pose, BONES) == MOTECH_OK);
    CHECK(gap_of(straight.joints, pose) < 0.2f);
    for (size_t i = 0; i < BONES; i++) {
        CHECK(pose[i].position.y > 0.0f && pose[i].position.y < 2.0f);
    }
    MoTechGibLimits sleepy = IN_LEVEL;
    sleepy.cull_resting = 1;
    CHECK(motech_gib_cull(g_api, straight.world, &sleepy, straight.gibs, &straight.count) ==
          MOTECH_OK);
    CHECK(straight.count == 0);
    (void)printf("carnage: %" PRIu64 " Hz, saved %zu bytes, hash %016" PRIx64 "\n", rate, size,
                 hash_of(jumpy.world));
    free(state);
    g_api->world_destroy(straight.world);
    g_api->world_destroy(jumpy.world);
}

/* Another ABI, a short table and missing arguments are refused. */
static void test_refusals(void) {
    MoTechPhysicsApi other = *g_api;
    other.table.abi_version = (MOTECH_ABI_MAJOR + 1u) << 16;
    CHECK(motech_physics_api_check(&other) == MOTECH_ERR_VERSION);
    MoTechPhysicsConfig config = {.table = MOTECH_TABLE_HEADER(MoTechPhysicsConfig),
                                  .tick_rate = {RATE, MOTECH_NS_PER_SECOND},
                                  .gravity = {0, -9.81f, 0},
                                  .max_bodies = 4,
                                  .max_ragdolls = 1,
                                  .threads = 1,
                                  .max_speed = MAX_SPEED,
                                  .max_spin = 25,
                                  .max_kick = 15,
                                  .rest_speed = 0.05f,
                                  .rest_seconds = 0.5f,
                                  .state_bytes = STATE_BYTES};
    MoTechPhysicsWorld *world = nullptr;
    MoTechPhysicsConfig bad = config;
    bad.table.abi_version = MOTECH_ABI_VERSION + 1u;
    CHECK(g_api->world_create(g_api->self, &bad, &world) == MOTECH_ERR_VERSION);
    bad = config;
    bad.table.struct_size = sizeof(MoTechTableHeader);
    CHECK(g_api->world_create(g_api->self, &bad, &world) == MOTECH_ERR_CONTRACT);
    bad = config;
    bad.gravity.y = -3.0e38f;
    CHECK(g_api->world_create(g_api->self, &bad, &world) == MOTECH_ERR_INVALID);
    CHECK(g_api->world_create(g_api->self, nullptr, &world) == MOTECH_ERR_INVALID);
    CHECK(g_api->world_create(g_api->self, &config, nullptr) == MOTECH_ERR_INVALID);
    CHECK(world == nullptr);

    uint64_t hash = 0;
    uint8_t byte = 0;
    size_t size = 0;
    MoTechBodyId body = 0;
    MoTechBodyState state = {0};
    CHECK(g_api->step(nullptr) == MOTECH_ERR_INVALID);
    CHECK(g_api->body_create(nullptr, nullptr, &body) == MOTECH_ERR_INVALID);
    CHECK(g_api->body_destroy(nullptr, 1) == MOTECH_ERR_INVALID);
    CHECK(g_api->body_state(nullptr, 1, &state) == MOTECH_ERR_INVALID);
    CHECK(g_api->body_set_state(nullptr, 1, &state) == MOTECH_ERR_INVALID);
    CHECK(g_api->body_set_mask(nullptr, 1, 1) == MOTECH_ERR_INVALID);
    CHECK(g_api->body_impulse(nullptr, 1, motech_vec3(0, 0, 0), nullptr) == MOTECH_ERR_INVALID);
    CHECK(g_api->raycast(nullptr, nullptr, nullptr) == MOTECH_ERR_INVALID);
    CHECK(g_api->ragdoll_destroy(nullptr, 1) == MOTECH_ERR_INVALID);
    CHECK(g_api->mesh_destroy(nullptr, 1) == MOTECH_ERR_INVALID);
    CHECK(g_api->state_hash(nullptr, &hash) == MOTECH_ERR_INVALID);
    CHECK(g_api->state_save(nullptr, &byte, 1, &size) == MOTECH_ERR_INVALID);
    CHECK(g_api->state_restore(nullptr, &byte, 1) == MOTECH_ERR_INVALID);
}

/* True when every number of a body state is finite. */
static bool finite_state(const MoTechBodyState *s) {
    return isfinite(motech_vec3_length(s->position)) &&
           isfinite(motech_quat_dot(s->rotation, s->rotation)) &&
           isfinite(motech_vec3_length(s->velocity)) && isfinite(motech_vec3_length(s->spin));
}

/* Values that are finite and valid but overflow the float math of the engine: each is refused or
 * held to the limits of the world, at any tick rate. */
static void test_extremes(uint64_t rate) {
    MoTechPhysicsWorld *world = open_world_at(1, rate);
    MoTechBodyDesc ball = {.shape = MOTECH_SHAPE_SPHERE,
                           .motion = MOTECH_MOTION_FREE,
                           .size = {0.5f, 0, 0},
                           .position = {0, 5, 0},
                           .rotation = {0, 0, 0, 1},
                           .mass = 2,
                           .friction = 0.5f,
                           .group = 1,
                           .mask = 1};
    MoTechBodyId id = 0;
    MoTechBodyDesc bad = ball;
    bad.mass = 1.0e-45f;
    CHECK(g_api->body_create(world, &bad, &id) == MOTECH_ERR_INVALID);
    bad.mass = 3.0e38f;
    CHECK(g_api->body_create(world, &bad, &id) == MOTECH_ERR_INVALID);
    bad = ball;
    bad.size.x = 1.0e-30f;
    CHECK(g_api->body_create(world, &bad, &id) == MOTECH_ERR_INVALID);
    bad.size.x = 1.0e30f;
    CHECK(g_api->body_create(world, &bad, &id) == MOTECH_ERR_INVALID);
    CHECK(g_api->body_create(world, &ball, &id) == MOTECH_OK);
    MoTechBodyMatter feather = {.mass = 1.0e-45f};
    CHECK(g_api->body_set_matter(world, id, &feather) == MOTECH_ERR_INVALID);

    MoTechBodyState state = {0};
    CHECK(g_api->body_state(world, id, &state) == MOTECH_OK);
    state.velocity = motech_vec3(3.0e38f, 0, 0);
    CHECK(g_api->body_set_state(world, id, &state) == MOTECH_OK);
    CHECK(g_api->body_state(world, id, &state) == MOTECH_OK);
    CHECK(fabsf(state.velocity.x - MAX_SPEED) < 0.01f);
    MoTechVec3 nowhere = {3.0e38f, 0, 0};
    CHECK(g_api->body_impulse(world, id, motech_vec3(0, 1, 0), &nowhere) == MOTECH_ERR_INVALID);
    CHECK(g_api->body_impulse(world, id, motech_vec3(NAN, 0, 0), nullptr) == MOTECH_ERR_INVALID);
    CHECK(g_api->body_impulse(world, id, motech_vec3(0, 3.0e38f, 0), nullptr) == MOTECH_OK);

    MoTechBodyDesc lift = ball;
    lift.motion = MOTECH_MOTION_MOVED;
    lift.mass = 0;
    lift.position = motech_vec3(10, 0, 0);
    MoTechBodyId mover = 0;
    CHECK(g_api->body_create(world, &lift, &mover) == MOTECH_OK);
    MoTechPose far = {{3.0e38f, 0, 0}, {0, 0, 0, 1}};
    CHECK(g_api->body_move(world, mover, &far) == MOTECH_ERR_INVALID);
    far.position = motech_vec3(NAN, 0, 0);
    CHECK(g_api->body_move(world, mover, &far) == MOTECH_ERR_INVALID);

    MoTechRayHit hit;
    MoTechRay ray = {{INFINITY, 0, 0}, {1, 0, 0}, 5, 1};
    CHECK(g_api->raycast(world, &ray, &hit) == MOTECH_ERR_INVALID);

    for (int i = 0; i < 8; i++) {
        CHECK(g_api->step(world) == MOTECH_OK);
    }
    CHECK(g_api->body_state(world, id, &state) == MOTECH_OK && finite_state(&state));
    CHECK(g_api->body_state(world, mover, &state) == MOTECH_OK && finite_state(&state));
    g_api->world_destroy(world);
}

/* The places of a saved world of one ragdoll of two bones, after the header of 32 bytes. */
enum {
    BODY_AT = 32,
    BODY_BYTES = 124,
    DOLL_AT = BODY_AT + 2 * BODY_BYTES,
    DOLL_BYTES = 28,
    IDS_AT = DOLL_AT + DOLL_BYTES,
    JOINTS_AT = IDS_AT + 8,
    JOINT_BYTES = 112,
    STRENGTHS_AT = JOINTS_AT + 2 * JOINT_BYTES,
    ORDER_AT = STRENGTHS_AT + 8,
    SPOILED_BYTES = 4096
};

/* A state with one field spoiled is refused before the world changes. */
static void refuse_spoiled(MoTechPhysicsWorld *world, const uint8_t *state, size_t size, size_t at,
                           const void *bytes, size_t count) {
    static uint8_t copy[SPOILED_BYTES];
    uint64_t before = hash_of(world);
    memcpy(copy, state, size);
    memcpy(copy + at, bytes, count);
    CHECK(g_api->state_restore(world, copy, size) == MOTECH_ERR_FORMAT);
    CHECK(hash_of(world) == before);
}

static void test_spoiled_state(uint64_t rate) {
    MoTechPhysicsWorld *world = open_world_at(1, rate);
    static MoTechRagdollJoint joints[BONES];
    make_person(joints, motech_vec3(0, 1, 0), motech_vec3(0, 0, 0));
    MoTechRagdollDesc desc = {joints, 2};
    MoTechRagdollId doll = 0;
    CHECK(g_api->ragdoll_create(world, &desc, &doll) == MOTECH_OK);
    MoTechQuat targets[2] = {{0, 0, 0, 1}, {0, 0, 0, 1}};
    float strengths[2] = {0.5f, 0.5f};
    MoTechRagdollDrive drive = {targets, strengths, 2, 1.0e30f, 1.0f, 60.0f};
    CHECK(g_api->ragdoll_drive(world, doll, &drive) == MOTECH_ERR_INVALID);
    drive.hertz = 8.0f;
    drive.damping_ratio = 1.0e30f;
    CHECK(g_api->ragdoll_drive(world, doll, &drive) == MOTECH_ERR_INVALID);
    drive.damping_ratio = 1.0f;
    CHECK(g_api->ragdoll_drive(world, doll, &drive) == MOTECH_OK);
    CHECK(g_api->step(world) == MOTECH_OK);

    static uint8_t state[SPOILED_BYTES];
    size_t size = 0;
    CHECK(g_api->state_save(world, state, sizeof(state), &size) == MOTECH_OK);
    uint32_t order = 0;
    memcpy(&order, state + ORDER_AT, sizeof(order));
    CHECK(size > ORDER_AT + 4 && order == 1u); /* the places above match the format */

    const int32_t orphan = -1;
    refuse_spoiled(world, state, size, JOINTS_AT + JOINT_BYTES + MOTECH_RAGDOLL_BONE_BYTES, &orphan,
                   sizeof(orphan));
    char endless[MOTECH_RAGDOLL_BONE_BYTES];
    memset(endless, 'x', sizeof(endless));
    refuse_spoiled(world, state, size, JOINTS_AT, endless, sizeof(endless));
    const uint32_t stray = 0xffffu;
    refuse_spoiled(world, state, size, ORDER_AT, &stray, sizeof(stray));
    const float nothing = NAN;
    refuse_spoiled(world, state, size, STRENGTHS_AT + 4, &nothing, sizeof(nothing));
    refuse_spoiled(world, state, size, DOLL_AT + 16, &nothing, sizeof(nothing)); /* hertz */
    const uint32_t unused = 0;
    refuse_spoiled(world, state, size, DOLL_AT, &unused, sizeof(unused));
    refuse_spoiled(world, state, size, BODY_AT + 12, &unused, sizeof(unused)); /* owner */
    refuse_spoiled(world, state, size, IDS_AT, &stray, sizeof(stray));

    CHECK(g_api->state_restore(world, state, size) == MOTECH_OK);
    CHECK(g_api->step(world) == MOTECH_OK);
    g_api->world_destroy(world);
}

static void print_line(void *user, const char *line) {
    (void)user;
    (void)fprintf(stderr, "%s\n", line);
}

/* A GameMod on this plugin gives equal bits twice, after rollbacks and on many threads. */
static void test_proof(void) {
    const MoTechReferenceProof proof = {.physics = g_api,
                                        .ticks = MOTECH_PROOF_TICKS_USUAL,
                                        .back = PROOF_BACK,
                                        .threads = THREADS};
    MoTechConformance report;
    MoTechProofResult result;
    motech_conformance_init(&report, print_line, nullptr);
    CHECK(motech_conformance_reference_proof(&report, &proof, &result) == MOTECH_OK);
    (void)printf("proof: %u ticks, %u failed, hash %016" PRIx64 "\n", proof.ticks, report.failed,
                 result.hash);
    CHECK(result.hash == PROOF_HASH);
}

int main(void) {
    MoTechJolt *plugin = nullptr;
    MoTechJolt *second = nullptr;
    CHECK(motech_jolt_create(nullptr) == MOTECH_ERR_INVALID);
    CHECK(motech_jolt_create(&plugin) == MOTECH_OK);
    CHECK(motech_jolt_create(&second) == MOTECH_OK); /* both share one engine setup */
    motech_jolt_destroy(second);
    motech_jolt_destroy(nullptr);
    g_api = motech_jolt_api(plugin);
    if (!g_api) {
        return 1;
    }
    MoTechConformance report;
    motech_conformance_init(&report, print_line, nullptr);
    CHECK(motech_conformance_physics(&report, g_api) == MOTECH_OK);
    (void)printf("conformance: %u passed, %u failed\n", report.passed, report.failed);
    test_pile(1);
    test_pile(THREADS);
    test_rollback(1);
    test_rollback(THREADS);
    test_proof();
    test_carnage(37);
    test_carnage(984);
    test_refusals();
    test_extremes(37);
    test_extremes(984);
    test_spoiled_state(37);
    test_spoiled_state(984);
    motech_jolt_destroy(plugin);
    (void)printf("test_jolt: %d checks, %d failed\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
