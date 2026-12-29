#include <inttypes.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "heavy_trunk.h"
#include "joint_measure.h"
#include "motech/conformance.h"
#include "motech/conformance_proof.h"
#include "motech/debris.h"
#include "motech/ragdoll_anatomy.h"
#include "motech_jolt.h"

/*
 * The plugin passes the contract checks, a pile of ten people settles within the limits, and a
 * rollback across several deaths gives the same bits. The hash at the end is the same on every
 * processor, so an x86 run and an arm64 run compare against one number.
 */

constexpr uint64_t PILE_HASH = 0x9b189505c560dcea;
constexpr uint64_t PROOF_HASH = 0xeb6361bb94289c9a;
constexpr uint32_t THREADS = 4;
constexpr uint32_t PROOF_BACK = 8;
constexpr int RATE = 60;
constexpr int PEOPLE = 10;
constexpr size_t BONES = 11;
constexpr size_t STATE_BYTES = 1048576;
constexpr float MAX_SPEED = 25.0f;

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

/* The collision steps this test game asks for, so no step is longer than a tick of RATE. */
static uint32_t steps_of(uint64_t rate) {
    return (uint32_t)((RATE + rate - 1) / rate);
}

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
    uint32_t anatomy;
} Limb;

/* 11 capsules and 73 kg, standing with its arms out, x to its left, y up, z to its front. */
static const Limb PERSON[BONES] = {
    {"hips", -1, {-0.07f, 1, 0}, {0.07f, 1, 0}, 0.13f, 12, {0, 0, 0}, 0},
    {"chest", 0, {0, 1.22f, 0}, {0, 1.42f, 0}, 0.15f, 22, {0, 1.12f, 0}, MOTECH_ANATOMY_SPINE},
    {"head", 1, {0, 1.62f, 0}, {0, 1.7f, 0}, 0.1f, 5.5f, {0, 1.54f, 0}, MOTECH_ANATOMY_NECK},
    {"arm_l",
     1,
     {0.24f, 1.42f, 0},
     {0.44f, 1.42f, 0},
     0.05f,
     5.5f,
     {0.2f, 1.42f, 0},
     MOTECH_ANATOMY_SHOULDER},
    {"hand_l",
     3,
     {0.52f, 1.42f, 0},
     {0.8f, 1.42f, 0},
     0.045f,
     2,
     {0.48f, 1.42f, 0},
     MOTECH_ANATOMY_ELBOW},
    {"arm_r",
     1,
     {-0.24f, 1.42f, 0},
     {-0.44f, 1.42f, 0},
     0.05f,
     5.5f,
     {-0.2f, 1.42f, 0},
     MOTECH_ANATOMY_SHOULDER},
    {"hand_r",
     5,
     {-0.52f, 1.42f, 0},
     {-0.8f, 1.42f, 0},
     0.045f,
     2,
     {-0.48f, 1.42f, 0},
     MOTECH_ANATOMY_ELBOW},
    {"leg_l",
     0,
     {0.09f, 0.87f, 0},
     {0.09f, 0.55f, 0},
     0.075f,
     8,
     {0.09f, 0.92f, 0},
     MOTECH_ANATOMY_HIP},
    {"foot_l",
     7,
     {0.09f, 0.45f, 0},
     {0.09f, 0.08f, 0},
     0.06f,
     4.5f,
     {0.09f, 0.5f, 0},
     MOTECH_ANATOMY_KNEE},
    {"leg_r",
     0,
     {-0.09f, 0.87f, 0},
     {-0.09f, 0.55f, 0},
     0.075f,
     8,
     {-0.09f, 0.92f, 0},
     MOTECH_ANATOMY_HIP},
    {"foot_r",
     9,
     {-0.09f, 0.45f, 0},
     {-0.09f, 0.08f, 0},
     0.06f,
     4.5f,
     {-0.09f, 0.5f, 0},
     MOTECH_ANATOMY_KNEE},
};

/* The direction of a limb from its start to its end. */
static MoTechVec3 way_of(const Limb *limb) {
    return motech_vec3_normalize(motech_vec3_sub(limb->to, limb->from));
}

/* Ties a limb of a person to its parent the way its anatomy says. */
static void tie(MoTechRagdollJoint out[BONES], size_t index) {
    const Limb *limb = &PERSON[index];
    const MoTechBodyDesc *upper = &out[limb->parent].body;
    const MoTechTrunk trunk = {{limb->anchor.x < 0 ? -1.0f : 1.0f, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    MoTechJointPlace place = {.anatomy = limb->anatomy,
                              .parent = {upper->position, upper->rotation},
                              .child = {out[index].body.position, out[index].body.rotation},
                              .pivot = limb->anchor,
                              .bone = way_of(limb)};
    CHECK(motech_joint_stance(&trunk, way_of(&PERSON[limb->parent]), &place) == MOTECH_OK);
    CHECK(motech_joint_bind(&place, &out[index]) == MOTECH_OK);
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
            tie(out, i);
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
                                  .state_bytes = STATE_BYTES,
                                  .collision_steps = steps_of(rate)};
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

/* A blast under a person throws every bone up and away from it. The flight has the same bits on any
 * number of threads. */
static uint64_t play_blast(uint32_t threads) {
    MoTechPhysicsWorld *world = open_world(threads);
    add_level(world);
    static MoTechRagdollJoint joints[BONES];
    const MoTechRagdollId doll = kill(world, 0, joints);
    MoTechBodyId bones[BONES];
    MoTechVec3 before[BONES];
    MoTechBodyState state = {0};
    for (size_t i = 0; i < BONES; i++) {
        CHECK(g_api->ragdoll_bone(world, doll, PERSON[i].name, &bones[i]) == MOTECH_OK);
        CHECK(g_api->body_state(world, bones[i], &state) == MOTECH_OK);
        before[i] = state.velocity;
    }
    CHECK(g_api->body_state(world, bones[0], &state) == MOTECH_OK);
    MoTechBlast blast = {.center = motech_vec3_sub(state.position, motech_vec3(0, 3, 0)),
                         .up = {0, 1, 0},
                         .radius = 8.0f,
                         .impulse = 20.0f,
                         .lift = 0.5f,
                         .max_impulse = 12.0f};
    CHECK(motech_physics_blast_impulse(g_api, world, &blast, bones, BONES) == (int)BONES);
    for (size_t i = 0; i < BONES; i++) {
        CHECK(g_api->body_state(world, bones[i], &state) == MOTECH_OK);
        CHECK(state.velocity.y > before[i].y);
    }
    const uint64_t thrown = hash_of(world);
    blast.center.x += 100.0f; /* out of reach, so not a bit changes */
    CHECK(motech_physics_blast_impulse(g_api, world, &blast, bones, BONES) == 0);
    CHECK(hash_of(world) == thrown);
    for (int tick = 0; tick < RATE; tick++) {
        CHECK(g_api->step(world) == MOTECH_OK);
    }
    for (size_t i = 0; i < BONES; i++) {
        CHECK(g_api->body_state(world, bones[i], &state) == MOTECH_OK);
        CHECK(motech_vec3_length(state.velocity) <= MAX_SPEED + 0.01f);
        CHECK(state.position.y > 0.0f);
    }
    const uint64_t hash = hash_of(world);
    g_api->world_destroy(world);
    return hash;
}

/* Lets every two bones of a person meet that no joint ties, or none. */
static void set_contacts(MoTechPhysicsWorld *world, MoTechRagdollId doll, bool on) {
    uint64_t touches[BONES] = {0};
    for (size_t i = 1; on && i < BONES; i++) {
        touches[i] = ((UINT64_C(1) << i) - 1u) & ~(UINT64_C(1) << (unsigned)PERSON[i].parent);
    }
    CHECK(g_api->ragdoll_contacts(world, doll, touches, BONES) == MOTECH_OK);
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
    if (tick == 28 || tick == 100) { /* its bones meet each other for a while */
        set_contacts(world, 2u, tick == 28);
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
        if (start >= 2 * BACK) { /* and the bones of the second person meet when they should not */
            set_contacts(jumpy, 2u, start <= 28 || start > 100);
        }
        for (int i = 0; i < BACK; i++) {
            CHECK(g_api->step(jumpy) == MOTECH_OK);
        }
        CHECK(g_api->state_restore(jumpy, state, size) == MOTECH_OK);
        for (int again = 0; again < BACK; again++) {
            const int tick = start + again;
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

constexpr size_t PIECES = 4;
constexpr uint64_t PIECE_SECONDS = 6;

/* One world with a corpse, three pieces that land on the floor and one flung off its edge. */
typedef struct Carnage {
    MoTechPhysicsWorld *world;
    MoTechRagdollJoint joints[BONES];
    MoTechRagdollId corpse;
    MoTechBodyId pieces[PIECES];
    size_t count;
} Carnage;

/* Wide to the sides, so the flung piece goes only when it has fallen below the floor. */
static const MoTechDebrisLimits IN_LEVEL = {{-40, -1, -40}, {40, 20, 40}, 0};

static void open_carnage(Carnage *c, uint32_t threads, uint64_t rate) {
    static const float at[PIECES] = {-3, -5, -7, 9};
    static const MoTechVec3 push[PIECES] = {{-1, 3, 1}, {0, 4, -1}, {1, 2, 0}, {14, 2, 0}};
    c->world = open_world_at(threads, rate);
    add_level(c->world);
    c->corpse = kill(c->world, 0, c->joints);
    c->count = PIECES;
    for (size_t i = 0; i < PIECES; i++) {
        MoTechDebrisThrow thrown = {.body = {.shape = MOTECH_SHAPE_BOX,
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
        CHECK(motech_debris_spawn(g_api, c->world, &thrown, &c->pieces[i]) == MOTECH_OK);
    }
}

static uint64_t carnage_tick(Carnage *c) {
    CHECK(g_api->step(c->world) == MOTECH_OK);
    CHECK(motech_debris_cull(g_api, c->world, &IN_LEVEL, c->pieces, &c->count) == MOTECH_OK);
    return hash_of(c->world);
}

/* At any tick rate the pieces and the corpse give the same bits on one thread and on many, also
 * when a rollback brings a culled piece back. The list of pieces rolls back with the world. */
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
    CHECK(saved.count == PIECES);
    for (uint64_t tick = 0; tick < rate; tick++) {
        (void)carnage_tick(&jumpy);
    }
    CHECK(jumpy.count == PIECES - 1); /* the flung piece left the level and was culled */
    CHECK(g_api->state_restore(jumpy.world, state, size) == MOTECH_OK);
    jumpy = saved;
    for (uint64_t tick = rate / 2; tick < PIECE_SECONDS * rate; tick++) {
        CHECK(carnage_tick(&straight) == carnage_tick(&jumpy));
    }
    CHECK(straight.count == PIECES - 1 && jumpy.count == PIECES - 1);

    for (size_t i = 0; i < straight.count; i++) {
        MoTechBodyState piece = {0};
        CHECK(g_api->body_state(straight.world, straight.pieces[i], &piece) == MOTECH_OK);
        CHECK(piece.resting == 1 && piece.position.y > 0.0f && piece.position.y < 0.5f);
    }
    MoTechPose pose[BONES];
    CHECK(g_api->ragdoll_pose(straight.world, straight.corpse, pose, BONES) == MOTECH_OK);
    CHECK(gap_of(straight.joints, pose) < 0.2f);
    for (size_t i = 0; i < BONES; i++) {
        CHECK(pose[i].position.y > 0.0f && pose[i].position.y < 2.0f);
    }
    MoTechDebrisLimits sleepy = IN_LEVEL;
    sleepy.cull_resting = 1;
    CHECK(motech_debris_cull(g_api, straight.world, &sleepy, straight.pieces, &straight.count) ==
          MOTECH_OK);
    CHECK(straight.count == 0);
    (void)printf("carnage: %" PRIu64 " Hz, saved %zu bytes, hash %016" PRIx64 "\n", rate, size,
                 hash_of(jumpy.world));
    free(state);
    g_api->world_destroy(straight.world);
    g_api->world_destroy(jumpy.world);
}

constexpr uint32_t HEAVY_BODIES = 4096;
constexpr uint32_t HEAVY_PEOPLE = 40;
constexpr uint32_t HEAVY_BOXES = 256;
constexpr uint32_t HEAVY_STEPS = 120;
constexpr uint64_t OLD_SCRATCH_BYTES = UINT64_C(4) * 1024 * 1024;
constexpr uint64_t SCRATCH_FLOOR = UINT64_C(16) * 1024 * 1024;

static void add_box(MoTechPhysicsWorld *world, uint32_t motion, MoTechVec3 size, MoTechVec3 at);

/* A crowd of ragdolls falls into a heap of boxes. Returns the hash at the end and writes the use of
 * the scratch block. */
static uint64_t play_heavy(uint32_t threads, uint64_t rate, MoTechJoltScratch *use) {
    MoTechPhysicsConfig config = {.table = MOTECH_TABLE_HEADER(MoTechPhysicsConfig),
                                  .tick_rate = {rate, MOTECH_NS_PER_SECOND},
                                  .gravity = {0, -9.81f, 0},
                                  .max_bodies = HEAVY_BODIES,
                                  .max_ragdolls = HEAVY_PEOPLE,
                                  .threads = threads,
                                  .max_speed = MAX_SPEED,
                                  .max_spin = 25,
                                  .max_kick = 15,
                                  .rest_speed = 0.05f,
                                  .rest_seconds = 0.5f,
                                  .state_bytes = STATE_BYTES,
                                  .collision_steps = steps_of(rate)};
    MoTechPhysicsWorld *world = nullptr;
    CHECK(g_api->world_create(g_api->self, &config, &world) == MOTECH_OK);
    if (!world) {
        exit(1);
    }
    add_level(world);
    for (uint32_t i = 0; i < HEAVY_BOXES; i++) {
        uint32_t column = i % 8;
        uint32_t row = i / 8 % 8;
        uint32_t layer = i / 64;
        add_box(world, MOTECH_MOTION_FREE, motech_vec3(0.2f, 0.2f, 0.2f),
                motech_vec3(0.38f * (float)column - 1.3f, 0.2f + 0.38f * (float)layer,
                            0.38f * (float)row - 1.3f));
    }
    static MoTechRagdollJoint joints[BONES];
    for (uint32_t p = 0; p < HEAVY_PEOPLE; p++) {
        uint32_t column = p % 5;
        uint32_t layer = p / 5;
        MoTechVec3 at = motech_vec3(0.4f * (float)column - 0.8f, 1.0f + 0.3f * (float)layer,
                                    0.07f * (float)(p % 3));
        make_person(joints, at, motech_vec3(0, -2, 0));
        MoTechRagdollDesc desc = {joints, BONES};
        MoTechRagdollId id = 0;
        CHECK(g_api->ragdoll_create(world, &desc, &id) == MOTECH_OK);
    }
    for (uint32_t tick = 0; tick < HEAVY_STEPS; tick++) {
        CHECK(g_api->step(world) == MOTECH_OK);
    }
    CHECK(motech_jolt_scratch(world, use) == MOTECH_OK);
    uint64_t hash = hash_of(world);
    g_api->world_destroy(world);
    return hash;
}

/* Heavy steps stay inside the scratch block, also where they need more than its floor. */
static void test_scratch(uint64_t rate) {
    MoTechJoltScratch one = {0};
    MoTechJoltScratch many = {0};
    CHECK(play_heavy(1, rate, &one) == play_heavy(THREADS, rate, &many));
    CHECK(one.heap_fallbacks == 0 && many.heap_fallbacks == 0);
    CHECK(one.block_bytes > SCRATCH_FLOOR && many.block_bytes == one.block_bytes);
    CHECK(one.peak_bytes > OLD_SCRATCH_BYTES && one.peak_bytes <= one.block_bytes);
    CHECK(many.peak_bytes > OLD_SCRATCH_BYTES && many.peak_bytes <= many.block_bytes);
    (void)printf("scratch: %" PRIu64 " Hz, block %" PRIu64 ", peak %" PRIu64 " and %" PRIu64
                 " bytes\n",
                 rate, one.block_bytes, one.peak_bytes, many.peak_bytes);

    MoTechPhysicsWorld *world = open_world_at(1, rate);
    MoTechJoltScratch use = {0};
    CHECK(motech_jolt_scratch(world, &use) == MOTECH_OK);
    CHECK(use.block_bytes == SCRATCH_FLOOR && use.peak_bytes == 0 && use.heap_fallbacks == 0);
    CHECK(motech_jolt_scratch(nullptr, &use) == MOTECH_ERR_INVALID);
    CHECK(motech_jolt_scratch(world, nullptr) == MOTECH_ERR_INVALID);
    g_api->world_destroy(world);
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
                                  .state_bytes = STATE_BYTES,
                                  .collision_steps = 1};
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
    const uint64_t touch = 0;
    CHECK(g_api->ragdoll_contacts(nullptr, 1, &touch, 1) == MOTECH_ERR_INVALID);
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

/* Finite places, frictions, anchors and world limits that the float math of the engine cannot hold
 * are refused and leave the world as it was. Stale ids are never taken. */
static void test_far(uint64_t rate) {
    MoTechPhysicsConfig config = {.table = MOTECH_TABLE_HEADER(MoTechPhysicsConfig),
                                  .tick_rate = {rate, MOTECH_NS_PER_SECOND},
                                  .gravity = {0, -9.81f, 0},
                                  .max_bodies = 4,
                                  .max_ragdolls = 1,
                                  .threads = 1,
                                  .max_speed = MAX_SPEED,
                                  .max_spin = 25,
                                  .max_kick = 15,
                                  .rest_speed = 0.05f,
                                  .rest_seconds = 0.5f,
                                  .state_bytes = STATE_BYTES,
                                  .collision_steps = steps_of(rate)};
    MoTechPhysicsWorld *world = nullptr;
    float *limits[] = {&config.max_speed, &config.max_spin, &config.max_kick};
    for (size_t i = 0; i < sizeof(limits) / sizeof(limits[0]); i++) {
        const float kept = *limits[i];
        *limits[i] = 3.0e38f;
        CHECK(g_api->world_create(g_api->self, &config, &world) == MOTECH_ERR_INVALID);
        *limits[i] = kept;
    }
    CHECK(world == nullptr);

    world = open_world_at(1, rate);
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
    bad.position.x = 3.0e38f;
    CHECK(g_api->body_create(world, &bad, &id) == MOTECH_ERR_INVALID);
    bad = ball;
    bad.friction = 1.0e30f;
    CHECK(g_api->body_create(world, &bad, &id) == MOTECH_ERR_INVALID);
    CHECK(g_api->body_create(world, &ball, &id) == MOTECH_OK);
    const uint64_t before = hash_of(world);

    const MoTechBodyMatter rough = {.mass = 2, .friction = 1.0e30f};
    CHECK(g_api->body_set_matter(world, id, &rough) == MOTECH_ERR_INVALID);
    MoTechBodyState state = {0};
    CHECK(g_api->body_state(world, id, &state) == MOTECH_OK);
    state.position.z = -2.0e7f;
    CHECK(g_api->body_set_state(world, id, &state) == MOTECH_ERR_INVALID);
    bad = ball;
    bad.position.y = 2.0e7f;
    MoTechOverlap inside;
    CHECK(g_api->overlap(world, &bad, &inside) == MOTECH_ERR_INVALID);
    MoTechRayHit hit;
    MoTechRay ray = {{2.0e7f, 0, 0}, {-1, 0, 0}, 5, 1};
    CHECK(g_api->raycast(world, &ray, &hit) == MOTECH_ERR_INVALID);
    ray = (MoTechRay){{0, 0, 0}, {0, 1, 0}, 3.0e38f, 1};
    CHECK(g_api->raycast(world, &ray, &hit) == MOTECH_ERR_INVALID);
    const MoTechVec3 corners[] = {{0, 0, 0}, {0, 0, 3.0e38f}, {3.0e38f, 0, 0}};
    const uint32_t indices[] = {0, 1, 2};
    const uint16_t surfaces[] = {0};
    const MoTechLevelMesh mesh = {corners, indices, surfaces, 3, 1};
    MoTechMeshId level = 0;
    CHECK(g_api->mesh_create(world, &mesh, &level) == MOTECH_ERR_INVALID);

    static MoTechRagdollJoint joints[BONES];
    make_person(joints, motech_vec3(0, 1, 0), motech_vec3(0, 0, 0));
    joints[1].child_frame.position.x = 1.0e30f;
    MoTechRagdollDesc desc = {joints, 2};
    MoTechRagdollId doll = 0;
    CHECK(g_api->ragdoll_create(world, &desc, &doll) == MOTECH_ERR_INVALID);
    CHECK(hash_of(world) == before);

    CHECK(g_api->body_destroy(world, id) == MOTECH_OK);
    CHECK(g_api->body_destroy(world, id) == MOTECH_ERR_NOT_FOUND);
    CHECK(g_api->body_state(world, id, &state) == MOTECH_ERR_NOT_FOUND);
    MoTechBodyId next = 0;
    CHECK(g_api->body_create(world, &ball, &next) == MOTECH_OK && next != id);
    CHECK(g_api->body_set_mask(world, id, 1) == MOTECH_ERR_NOT_FOUND);
    joints[1].child_frame.position.x = 0;
    CHECK(g_api->ragdoll_create(world, &desc, &doll) == MOTECH_OK);
    CHECK(g_api->ragdoll_destroy(world, doll) == MOTECH_OK);
    CHECK(g_api->ragdoll_destroy(world, doll) == MOTECH_ERR_NOT_FOUND);
    g_api->world_destroy(world);
}

/* A place set after a move and before its step holds, since the move is given up. */
static void test_set_after_move(uint64_t rate) {
    MoTechPhysicsWorld *world = open_world_at(1, rate);
    MoTechBodyDesc lift = {.shape = MOTECH_SHAPE_SPHERE,
                           .motion = MOTECH_MOTION_MOVED,
                           .size = {0.5f, 0, 0},
                           .rotation = {0, 0, 0, 1},
                           .group = 1,
                           .mask = 1};
    MoTechBodyId id = 0;
    CHECK(g_api->body_create(world, &lift, &id) == MOTECH_OK);
    const MoTechPose away = {{1, 0, 0}, {0, 0, 0, 1}};
    CHECK(g_api->body_move(world, id, &away) == MOTECH_OK);
    MoTechBodyState state = {0};
    CHECK(g_api->body_state(world, id, &state) == MOTECH_OK);
    state.position = motech_vec3(0, 3, 0);
    CHECK(g_api->body_set_state(world, id, &state) == MOTECH_OK);
    CHECK(g_api->step(world) == MOTECH_OK);
    CHECK(g_api->body_state(world, id, &state) == MOTECH_OK);
    CHECK(state.position.x == 0.0f && state.position.y == 3.0f);
    CHECK(motech_vec3_length(state.velocity) == 0.0f);
    g_api->world_destroy(world);
}

/* The places of a saved world of one ragdoll of two bones, after the header of 40 bytes. */
enum {
    TOTAL_AT = 24,
    DIGEST_AT = 32,
    BODY_AT = 40,
    BODY_BYTES = 124,
    DOLL_AT = BODY_AT + 2 * BODY_BYTES,
    DOLL_BYTES = 28,
    IDS_AT = DOLL_AT + DOLL_BYTES,
    JOINTS_AT = IDS_AT + 8,
    JOINT_BYTES = 136,
    STRENGTHS_AT = JOINTS_AT + 2 * JOINT_BYTES,
    TOUCHES_AT = STRENGTHS_AT + 8,
    ORDER_AT = TOUCHES_AT + 16,
    SPOILED_BYTES = 4096
};

/* Gives an altered state the size and the digest that it claims, as a forger would, so the checks
 * behind the digest are reached. */
static void seal(uint8_t *state, size_t size) {
    const uint64_t total = size;
    const uint64_t zero = 0;
    memcpy(state + TOTAL_AT, &total, sizeof(total));
    memcpy(state + DIGEST_AT, &zero, sizeof(zero));
    const uint64_t digest = motech_state_mix(MOTECH_STATE_HASH_START, state, size);
    memcpy(state + DIGEST_AT, &digest, sizeof(digest));
}

/* A state with one field spoiled is refused before the world changes. */
static void refuse_spoiled(MoTechPhysicsWorld *world, const uint8_t *state, size_t size, size_t at,
                           const void *bytes, size_t count) {
    static uint8_t copy[SPOILED_BYTES];
    uint64_t before = hash_of(world);
    memcpy(copy, state, size);
    memcpy(copy + at, bytes, count);
    CHECK(g_api->state_restore(world, copy, size) == MOTECH_ERR_FORMAT);
    seal(copy, size);
    CHECK(g_api->state_restore(world, copy, size) == MOTECH_ERR_FORMAT);
    CHECK(hash_of(world) == before);
}

/* The engine section of the world of `test_engine_section`: a floor, a box on it and five bones
 * with three ball joints and a hinge. */
enum {
    HOSTILE_BONES = 5,
    HOSTILE_BODIES = HOSTILE_BONES + 2,
    HOSTILE_BYTES = 16384,
    ENGINE_AT = BODY_AT + HOSTILE_BODIES * BODY_BYTES + DOLL_BYTES +
        HOSTILE_BONES * (4 + JOINT_BYTES + 4 + 8) + (HOSTILE_BONES - 1) * 4,
    DELTA_AT = ENGINE_AT + 1,
    GRAVITY_AT = DELTA_AT + 4,
    COUNT_AT = GRAVITY_AT + 12,
    FLOOR_AT = COUNT_AT + 4,
    FIXED_BYTES = 33,
    MOVING_BYTES = 134,
    BOX_AT = FLOOR_AT + FIXED_BYTES,
    PAIRS_AT = BOX_AT + (HOSTILE_BODIES - 1) * MOVING_BYTES,
    PAIR_AT = PAIRS_AT + 4,
    MANIFOLDS_AT = PAIR_AT + 8 + 24,
    MANIFOLD_AT = MANIFOLDS_AT + 4,
    POINTS_AT = MANIFOLD_AT + 16,
    HINGE_BYTES = 45,
    BALL_BYTES = 77,
    JOINTS_BYTES = 4 + 3 * BALL_BYTES + HINGE_BYTES
};

static void add_box(MoTechPhysicsWorld *world, uint32_t motion, MoTechVec3 size, MoTechVec3 at) {
    MoTechBodyDesc box = {.shape = MOTECH_SHAPE_BOX,
                          .motion = motion,
                          .size = size,
                          .position = at,
                          .rotation = {0, 0, 0, 1},
                          .mass = motion == MOTECH_MOTION_FREE ? 5.0f : 0.0f,
                          .friction = 0.5f,
                          .group = 1,
                          .mask = 1};
    MoTechBodyId id = 0;
    CHECK(g_api->body_create(world, &box, &id) == MOTECH_OK);
}

/* A refused state leaves the world as it was. */
static void refused(MoTechPhysicsWorld *world, const uint8_t *state, size_t size, uint64_t before) {
    CHECK(g_api->state_restore(world, state, size) == MOTECH_ERR_FORMAT);
    CHECK(hash_of(world) == before);
}

/* No damaged, cut, stretched or forged engine section changes the world, and the world that
 * refused them all still plays the same bits as one that never saw them. */
static void test_engine_section(uint64_t rate) {
    MoTechPhysicsWorld *world = open_world_at(1, rate);
    add_box(world, MOTECH_MOTION_FIXED, motech_vec3(5, 0.5f, 5), motech_vec3(0, -0.5f, 0));
    add_box(world, MOTECH_MOTION_FREE, motech_vec3(0.2f, 0.2f, 0.2f), motech_vec3(2, 0.2f, 0));
    static MoTechRagdollJoint joints[BONES];
    make_person(joints, motech_vec3(0, -0.8f, 0), motech_vec3(0, 0, 0));
    MoTechRagdollDesc desc = {joints, HOSTILE_BONES};
    MoTechRagdollId doll = 0;
    CHECK(g_api->ragdoll_create(world, &desc, &doll) == MOTECH_OK);
    MoTechQuat targets[HOSTILE_BONES];
    float strengths[HOSTILE_BONES];
    for (size_t i = 0; i < HOSTILE_BONES; i++) {
        targets[i] = motech_quat_identity();
        strengths[i] = 0.5f;
    }
    MoTechRagdollDrive drive = {targets, strengths, HOSTILE_BONES, 8.0f, 1.0f, 60.0f};
    CHECK(g_api->ragdoll_drive(world, doll, &drive) == MOTECH_OK);
    for (uint64_t tick = 0; tick < rate / 4; tick++) {
        CHECK(g_api->step(world) == MOTECH_OK);
    }

    static uint8_t state[HOSTILE_BYTES];
    static uint8_t copy[HOSTILE_BYTES];
    size_t size = 0;
    CHECK(g_api->state_save(world, state, sizeof(state), &size) == MOTECH_OK);
    CHECK(size > MANIFOLD_AT + JOINTS_BYTES && size < sizeof(state));
    const size_t joints_at = size - JOINTS_BYTES;
    uint32_t bodies = 0;
    uint32_t pairs = 0;
    uint32_t manifolds = 0;
    uint32_t swept = 0;
    uint32_t links = 0;
    memcpy(&bodies, state + COUNT_AT, sizeof(bodies));
    memcpy(&pairs, state + PAIRS_AT, sizeof(pairs));
    memcpy(&manifolds, state + MANIFOLDS_AT, sizeof(manifolds));
    memcpy(&swept, state + joints_at - 4, sizeof(swept));
    memcpy(&links, state + joints_at, sizeof(links));
    /* the places above match the format */
    CHECK(bodies == HOSTILE_BODIES && pairs > 0 && manifolds > 0 && swept == 0 &&
          links == HOSTILE_BONES - 1);
    const uint64_t before = hash_of(world);

    for (size_t cut = 0; cut < size; cut++) {
        memcpy(copy, state, size);
        refused(world, copy, cut, before);
        if (cut >= BODY_AT) {
            seal(copy, cut);
            refused(world, copy, cut, before);
        }
    }
    for (size_t bit = 0; bit < size * 8; bit++) {
        memcpy(copy, state, size);
        copy[bit / 8] ^= (uint8_t)(1u << (bit % 8));
        CHECK(g_api->state_restore(world, copy, size) != MOTECH_OK);
    }
    CHECK(hash_of(world) == before);
    memcpy(copy, state, size);
    copy[size] = 0;
    refused(world, copy, size + 1, before);
    seal(copy, size + 1);
    refused(world, copy, size + 1, before);

    static const size_t counts[] = {COUNT_AT, PAIRS_AT, MANIFOLDS_AT};
    const uint32_t endless = UINT32_MAX;
    for (size_t i = 0; i < sizeof(counts) / sizeof(counts[0]); i++) {
        memcpy(copy, state, size);
        memcpy(copy + counts[i], &endless, sizeof(endless));
        seal(copy, size);
        refused(world, copy, size, before);
    }

    const float nothing = NAN;
    const float other = 1.0f;
    const float backwards = -1.0f;
    const float flat[4] = {0, 0, 0, 0};
    const uint8_t two = 2;
    const uint8_t one = 1;
    const uint8_t off = 0;
    const uint16_t many = 5;
    const uint32_t stray = 0xffffu;
    const struct {
        size_t at;
        const void *bytes;
        size_t count;
    } spoils[] = {
        {ENGINE_AT, &one, 1},
        {DELTA_AT, &other, sizeof(other)},
        {GRAVITY_AT, &other, sizeof(other)},
        {COUNT_AT, &stray, sizeof(stray)},
        {FLOOR_AT, &stray, sizeof(stray)},
        {FLOOR_AT + 4, &one, 1},                      /* a fixed body that is awake */
        {BOX_AT + 4, &two, 1},                        /* no boolean */
        {BOX_AT + 5, &nothing, sizeof(nothing)},      /* position */
        {BOX_AT + 17, flat, sizeof(flat)},            /* rotation */
        {BOX_AT + 33, &nothing, sizeof(nothing)},     /* velocity */
        {BOX_AT + 93, &backwards, sizeof(backwards)}, /* radius of a resting check */
        {BOX_AT + MOVING_BYTES - 1, &off, 1},         /* a body that may not rest */
        {PAIR_AT, &stray, sizeof(stray)},             /* a contact with no body */
        {MANIFOLD_AT, &stray, sizeof(stray)},         /* a contact of another pair */
        {POINTS_AT, &many, sizeof(many)},             /* more points than a manifold has */
        {POINTS_AT + 2, &nothing, sizeof(nothing)},   /* contact normal */
        {joints_at - 4, &stray, sizeof(stray)},       /* more swept contacts than bytes */
        {joints_at, &stray, sizeof(stray)},           /* joint count */
        {joints_at + 4, &stray, sizeof(stray)},       /* joint index */
        {joints_at + 8, &off, 1},                     /* a joint that is let go */
        {joints_at + 9, &nothing, sizeof(nothing)},   /* impulse */
        {joints_at + 45, &stray, sizeof(stray)},      /* motor state of a ball */
        {size - 12, &stray, sizeof(stray)},           /* motor state of the hinge */
        {size - 4, &nothing, sizeof(nothing)},        /* target angle */
    };
    for (size_t i = 0; i < sizeof(spoils) / sizeof(spoils[0]); i++) {
        memcpy(copy, state, size);
        memcpy(copy + spoils[i].at, spoils[i].bytes, spoils[i].count);
        seal(copy, size);
        refused(world, copy, size, before);
    }

    /* every forged bit is either refused without a trace or is a state that can be left again */
    for (size_t bit = (size_t)ENGINE_AT * 8; bit < size * 8; bit++) {
        memcpy(copy, state, size);
        copy[bit / 8] ^= (uint8_t)(1u << (bit % 8));
        seal(copy, size);
        const int rc = g_api->state_restore(world, copy, size);
        if (rc == MOTECH_OK) {
            CHECK(g_api->state_restore(world, state, size) == MOTECH_OK);
        } else {
            CHECK(rc == MOTECH_ERR_FORMAT);
        }
        CHECK(hash_of(world) == before);
    }

    MoTechPhysicsWorld *twin = open_world_at(1, rate);
    CHECK(g_api->state_restore(twin, state, size) == MOTECH_OK);
    for (uint64_t tick = 0; tick < rate / 4; tick++) {
        CHECK(g_api->step(world) == MOTECH_OK && g_api->step(twin) == MOTECH_OK);
        CHECK(hash_of(world) == hash_of(twin));
    }
    g_api->world_destroy(world);
    g_api->world_destroy(twin);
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
    drive.damping_ratio = 0.0f;
    drive.hertz = 1.0e-30f; /* a stiffness of 0, which the solver would turn into NaN */
    CHECK(g_api->ragdoll_drive(world, doll, &drive) == MOTECH_ERR_INVALID);
    drive.hertz = 1.0e-3f;
    CHECK(g_api->ragdoll_drive(world, doll, &drive) == MOTECH_OK);
    CHECK(g_api->step(world) == MOTECH_OK);
    MoTechPose pose[2];
    CHECK(g_api->ragdoll_pose(world, doll, pose, 2) == MOTECH_OK);
    CHECK(isfinite(motech_vec3_length(pose[1].position)));
    drive.hertz = 8.0f;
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
    const uint64_t tied = 1; /* the second bone hangs on the first */
    refuse_spoiled(world, state, size, TOUCHES_AT + 8, &tied, sizeof(tied));
    refuse_spoiled(world, state, size, TOUCHES_AT, &tied, sizeof(tied));
    refuse_spoiled(world, state, size, DOLL_AT + 16, &nothing, sizeof(nothing)); /* hertz */
    const float faint = 1.0e-30f;
    refuse_spoiled(world, state, size, DOLL_AT + 16, &faint, sizeof(faint));
    const float distant = 1.0e30f; /* the x of the anchor in the child */
    refuse_spoiled(world, state, size,
                   JOINTS_AT + JOINT_BYTES + MOTECH_RAGDOLL_BONE_BYTES + 12 + sizeof(MoTechPose),
                   &distant, sizeof(distant));
    const uint32_t unused = 0;
    refuse_spoiled(world, state, size, DOLL_AT, &unused, sizeof(unused));
    refuse_spoiled(world, state, size, BODY_AT + 12, &unused, sizeof(unused)); /* owner */
    refuse_spoiled(world, state, size, IDS_AT, &stray, sizeof(stray));
    const float heavy = 1001.0f; /* a bone past the range of a joint */
    refuse_spoiled(world, state, size, BODY_AT + 20 + offsetof(MoTechBodyDesc, mass), &heavy,
                   sizeof(heavy));

    CHECK(g_api->state_restore(world, state, size) == MOTECH_OK);
    CHECK(g_api->step(world) == MOTECH_OK);
    g_api->world_destroy(world);
}

/* A world of its own size and largest kick. */
static MoTechPhysicsWorld *open_sized(uint64_t rate, uint32_t bodies, uint32_t dolls, float kick) {
    MoTechPhysicsConfig config = {.table = MOTECH_TABLE_HEADER(MoTechPhysicsConfig),
                                  .tick_rate = {rate, MOTECH_NS_PER_SECOND},
                                  .gravity = {0, -9.81f, 0},
                                  .max_bodies = bodies,
                                  .max_ragdolls = dolls,
                                  .threads = 1,
                                  .max_speed = MAX_SPEED,
                                  .max_spin = 25,
                                  .max_kick = kick,
                                  .rest_speed = 0.05f,
                                  .rest_seconds = 0.5f,
                                  .state_bytes = STATE_BYTES,
                                  .collision_steps = steps_of(rate)};
    MoTechPhysicsWorld *world = nullptr;
    CHECK(g_api->world_create(g_api->self, &config, &world) == MOTECH_OK);
    if (!world) {
        exit(1);
    }
    return world;
}

/* True when every bone of a ragdoll has a finite state. */
static bool finite_doll(MoTechPhysicsWorld *world, MoTechRagdollId doll, size_t bones) {
    bool finite = true;
    for (size_t i = 0; i < bones; i++) {
        MoTechBodyId bone = 0;
        MoTechBodyState state = {0};
        CHECK(g_api->ragdoll_bone(world, doll, PERSON[i].name, &bone) == MOTECH_OK);
        CHECK(g_api->body_state(world, bone, &state) == MOTECH_OK);
        finite = finite && finite_state(&state);
    }
    return finite;
}

/* The ends of what a bone may be. */
constexpr float BONE_EXTENT_LOW = 0.02f;
constexpr float BONE_EXTENT_HIGH = 2.0f;
constexpr float BONE_MASS_LOW = 0.1f;
constexpr float BONE_MASS_HIGH = 1000.0f;
constexpr float ANCHOR_HIGH = 4.0f;

/* A bone at one of the 8 corners of the range: two extents and the mass at an end. */
static void corner_bone(MoTechBodyDesc *body, size_t corner, uint32_t shape) {
    const float first = (corner & 1) != 0 ? BONE_EXTENT_HIGH : BONE_EXTENT_LOW;
    const float second = (corner & 2) != 0 ? BONE_EXTENT_HIGH : BONE_EXTENT_LOW;
    body->shape = shape;
    body->size = motech_vec3(first, second, shape == MOTECH_SHAPE_BOX ? first : 0);
    body->mass = (corner & 4) != 0 ? BONE_MASS_HIGH : BONE_MASS_LOW;
}

/* A bone or an anchor past the range of a joint is refused, since the solver turns it into NaN or
 * never comes back from its step. */
static void test_bone_range(uint64_t rate) {
    MoTechPhysicsWorld *world = open_sized(rate, 8, 2, 15);
    static MoTechRagdollJoint joints[BONES];
    make_person(joints, motech_vec3(0, 1, 0), motech_vec3(0, 0, 0));
    const MoTechRagdollDesc desc = {joints, 2};
    MoTechRagdollId doll = 0;
    const struct {
        float *field;
        float value;
    } wrong[] = {
        {&joints[1].body.size.x, 0.0199f},
        {&joints[1].body.size.x, 2.01f},
        {&joints[1].body.size.y, 1.0e-4f},
        {&joints[0].body.size.y, 1.0e6f},
        {&joints[0].body.mass, 0.099f},
        {&joints[1].body.mass, 1001.0f},
        {&joints[1].body.mass, 1.0e12f},
        {&joints[1].parent_frame.position.y, 4.01f},
        {&joints[1].child_frame.position.x, 1.0e6f},
    };
    for (size_t i = 0; i < sizeof(wrong) / sizeof(wrong[0]); i++) {
        const float kept = *wrong[i].field;
        *wrong[i].field = wrong[i].value;
        const int rc = g_api->ragdoll_create(world, &desc, &doll);
        CHECK(rc == MOTECH_ERR_INVALID);
        if (rc == MOTECH_OK) {
            CHECK(g_api->ragdoll_destroy(world, doll) == MOTECH_OK);
        }
        *wrong[i].field = kept;
    }
    g_api->world_destroy(world);
}

/* Ties a bone to its parent by two anchors, each in the space of its body, with the turn of the
 * bone against its parent. False when the bone lies along its own hinge. */
static bool tie_anchors(MoTechRagdollJoint *joint, uint32_t anatomy, MoTechVec3 along,
                        MoTechVec3 bend, const MoTechVec3 anchors[2], MoTechQuat turn) {
    const MoTechVec3 reach = motech_quat_rotate(turn, anchors[1]);
    const MoTechJointPlace place = {.anatomy = anatomy,
                                    .parent = {{0, 0, 0}, {0, 0, 0, 1}},
                                    .child = {motech_vec3_sub(anchors[0], reach), turn},
                                    .pivot = anchors[0],
                                    .bone = motech_vec3_normalize(motech_vec3_scale(reach, -1.0f)),
                                    .along = along,
                                    .bend = bend,
                                    .out = {1, 0, 0}};
    return motech_joint_bind(&place, joint) == MOTECH_OK;
}

/* Bones at the corners of the range, with the longest anchors, the strongest motors and a joint
 * torn far apart, stay finite at any rate, and the world can take back its own state. */
static void test_hostile_ragdolls(uint64_t rate) {
    static uint8_t state[SPOILED_BYTES];
    static MoTechRagdollJoint joints[BONES];
    make_person(joints, motech_vec3(0, 1, 0), motech_vec3(0, 0, 0));
    MoTechPhysicsWorld *world = open_sized(rate, 8, 2, 15);
    for (size_t c = 0; c < 64; c++) {
        const uint32_t shape = c % 3 == 0 ? MOTECH_SHAPE_BOX : MOTECH_SHAPE_CAPSULE;
        corner_bone(&joints[0].body, c % 8, shape);
        corner_bone(&joints[1].body, c / 8, shape);
        corner_bone(&joints[2].body, c / 8, shape);
        const size_t bones = c % 2 == 0 ? 2 : 3; /* the third hangs on a hinge */
        const MoTechVec3 anchors[2] = {{0, ANCHOR_HIGH, 0}, {ANCHOR_HIGH, 0, 0}};
        const MoTechVec3 along = motech_vec3(-1, 0, 0);
        const MoTechVec3 bend = motech_vec3(0, 0, 1);
        const MoTechQuat level = motech_quat_identity();
        CHECK(tie_anchors(&joints[1], MOTECH_ANATOMY_SHOULDER, along, bend, anchors, level));
        CHECK(tie_anchors(&joints[2], MOTECH_ANATOMY_ELBOW, along, bend, anchors, level));
        joints[2].parent = 1;
        const MoTechRagdollDesc desc = {joints, bones};
        MoTechRagdollId doll = 0;
        CHECK(g_api->ragdoll_create(world, &desc, &doll) == MOTECH_OK);
        MoTechQuat targets[3] = {{0, 0, 0, 1}, {0, 0, 0, 1}, {0, 0, 0, 1}};
        float strengths[3] = {1.0f, 1.0f, 1.0f};
        MoTechRagdollDrive drive = {targets, strengths, bones, 1.0e6f, 1.0e6f, 3.0e38f};
        CHECK(g_api->ragdoll_drive(world, doll, &drive) == MOTECH_OK);
        MoTechBodyId bone = 0;
        MoTechBodyState thrown = {0};
        CHECK(g_api->ragdoll_bone(world, doll, PERSON[1].name, &bone) == MOTECH_OK);
        CHECK(g_api->body_state(world, bone, &thrown) == MOTECH_OK);
        thrown.position.x = 1.0e7f;
        CHECK(g_api->body_set_state(world, bone, &thrown) == MOTECH_OK);
        bool finite = true;
        for (int tick = 0; tick < 8 && finite; tick++) {
            CHECK(g_api->step(world) == MOTECH_OK);
            finite = finite_doll(world, doll, bones);
        }
        size_t size = 0;
        CHECK(g_api->state_save(world, state, sizeof(state), &size) == MOTECH_OK);
        CHECK(finite && g_api->state_restore(world, state, size) == MOTECH_OK);
        CHECK(g_api->ragdoll_destroy(world, doll) == MOTECH_OK);
    }
    g_api->world_destroy(world);
}

/* Every broken skeleton is refused and leaves nothing behind, sixteen people live at once, and
 * churn gives every body and joint back. */
static void test_crowd(uint64_t rate) {
    constexpr uint32_t CROWD = 16;
    MoTechPhysicsWorld *world = open_sized(rate, CROWD * (uint32_t)BONES, CROWD, 15);
    static MoTechRagdollJoint joints[BONES];
    make_person(joints, motech_vec3(0, 1, 0), motech_vec3(0, 0, 0));
    MoTechRagdollId people[CROWD];
    MoTechRagdollDesc desc = {joints, BONES};
    const uint64_t empty = hash_of(world);

    MoTechRagdollId none = 0;
    const size_t counts[] = {0, MOTECH_RAGDOLL_MAX_JOINTS + 1, SIZE_MAX};
    for (size_t i = 0; i < sizeof(counts) / sizeof(counts[0]); i++) {
        const MoTechRagdollDesc wrong = {joints, counts[i]};
        CHECK(g_api->ragdoll_create(world, &wrong, &none) == MOTECH_ERR_INVALID);
    }
    static const int32_t parents[] = {-2, 5, 6, 64, INT32_MAX, INT32_MIN};
    for (size_t i = 0; i < sizeof(parents) / sizeof(parents[0]); i++) {
        const int32_t kept = joints[5].parent;
        joints[5].parent = parents[i];
        CHECK(g_api->ragdoll_create(world, &desc, &none) == MOTECH_ERR_INVALID);
        joints[5].parent = kept;
    }
    float *fields[] = {&joints[10].body.size.x,
                       &joints[10].body.size.y,
                       &joints[10].body.mass,
                       &joints[10].body.position.x,
                       &joints[10].body.rotation.w,
                       &joints[10].body.velocity.y,
                       &joints[10].body.spin.z,
                       &joints[10].body.friction,
                       &joints[10].body.damping,
                       &joints[10].parent_frame.position.x,
                       &joints[10].child_frame.rotation.w,
                       &joints[10].bend.z,
                       &joints[10].bend_min,
                       &joints[10].bend_max,
                       &joints[10].side_min,
                       &joints[10].side_max,
                       &joints[10].twist,
                       &joints[10].friction_torque};
    static const float wrong[] = {NAN, INFINITY, -INFINITY};
    for (size_t i = 0; i < sizeof(fields) / sizeof(fields[0]); i++) {
        const float kept = *fields[i];
        for (size_t k = 0; k < sizeof(wrong) / sizeof(wrong[0]); k++) {
            *fields[i] = wrong[k];
            CHECK(g_api->ragdoll_create(world, &desc, &none) == MOTECH_ERR_INVALID);
        }
        *fields[i] = kept;
    }
    CHECK(none == 0 && hash_of(world) == empty);

    for (int round = 0; round < 3; round++) {
        for (uint32_t p = 0; p < CROWD; p++) {
            make_person(joints, motech_vec3(3.0f * (float)p, 1, 0), motech_vec3(0, 0, 0));
            CHECK(g_api->ragdoll_create(world, &desc, &people[p]) == MOTECH_OK);
        }
        CHECK(g_api->ragdoll_create(world, &desc, &none) == MOTECH_ERR_FULL);
        for (int tick = 0; tick < 3; tick++) {
            CHECK(g_api->step(world) == MOTECH_OK);
        }
        for (uint32_t p = 0; p < CROWD; p++) {
            CHECK(finite_doll(world, people[p], BONES));
        }
        for (uint32_t p = 0; p < CROWD; p++) {
            CHECK(g_api->ragdoll_destroy(world, people[p]) == MOTECH_OK);
            CHECK(g_api->ragdoll_pose(world, people[p], nullptr, 0) == MOTECH_ERR_NOT_FOUND);
        }
    }
    g_api->world_destroy(world);
}

/* The grounded preset runs in the solver: a driven person falls onto the floor and stays whole, at
 * rates far apart. */
static void test_grounded_profile(uint64_t rate) {
    const MoTechRagdollProfile profile = motech_ragdoll_profile_grounded();
    MoTechPhysicsWorld *world = open_world_at(1, rate);
    add_level(world);
    static MoTechRagdollJoint joints[BONES];
    make_person(joints, motech_vec3(2, 0.2f, 2), motech_vec3(0, 0, 0));
    CHECK(motech_ragdoll_profile_apply(&profile, joints, BONES) == MOTECH_OK);
    MoTechRagdollDesc desc = {joints, BONES};
    MoTechRagdollId doll = 0;
    CHECK(g_api->ragdoll_create(world, &desc, &doll) == MOTECH_OK);
    MoTechQuat targets[BONES];
    float strengths[BONES];
    for (size_t i = 0; i < BONES; i++) {
        targets[i] = (MoTechQuat){0, 0, 0, 1};
        strengths[i] = 1.0f;
    }
    MoTechRagdollDrive drive = {.targets = targets,
                                .strengths = strengths,
                                .joint_count = BONES,
                                .hertz = profile.drive_hertz,
                                .damping_ratio = profile.drive_damping_ratio,
                                .max_torque = profile.drive_max_torque};
    CHECK(g_api->ragdoll_drive(world, doll, &drive) == MOTECH_OK);
    uint32_t ticks = 0;
    CHECK(motech_physics_seconds_to_ticks((MoTechTickRate){rate, MOTECH_NS_PER_SECOND},
                                          profile.death_seconds, &ticks) == MOTECH_OK);
    for (uint32_t tick = 0; tick < 3 * ticks; tick++) {
        CHECK(g_api->step(world) == MOTECH_OK);
    }
    MoTechPose pose[BONES];
    CHECK(g_api->ragdoll_pose(world, doll, pose, BONES) == MOTECH_OK);
    for (size_t i = 0; i < BONES; i++) {
        CHECK(pose[i].position.y > 0.0f && pose[i].position.y < 3.0f);
    }
    CHECK(gap_of(joints, pose) < 0.1f);
    g_api->world_destroy(world);
}

/* The way out of an overlap is a unit vector also where the shapes share their center, and broken
 * rays and probes are refused. */
static void test_hostile_queries(uint64_t rate) {
    static const MoTechVec3 size = {0.5f, 0.5f, 0.5f};
    for (uint32_t level = MOTECH_SHAPE_SPHERE; level <= MOTECH_SHAPE_CAPSULE; level++) {
        for (uint32_t probe = MOTECH_SHAPE_SPHERE; probe <= MOTECH_SHAPE_CAPSULE; probe++) {
            for (int scale = 0; scale < 3; scale++) {
                static const float by[] = {0.1f, 1.0f, 1.0e6f};
                MoTechPhysicsWorld *world = open_sized(rate, 4, 1, 15);
                MoTechBodyDesc body = {.shape = level,
                                       .motion = MOTECH_MOTION_FIXED,
                                       .size = motech_vec3_scale(size, 2.0f * by[scale]),
                                       .rotation = {0, 0, 0, 1},
                                       .group = 1,
                                       .mask = 1};
                MoTechBodyId id = 0;
                CHECK(g_api->body_create(world, &body, &id) == MOTECH_OK);
                body.shape = probe;
                body.size = motech_vec3_scale(size, by[scale]);
                MoTechOverlap inside = {0};
                const int rc = g_api->overlap(world, &body, &inside);
                const float length = motech_vec3_length(inside.way_out);
                if (rc != 1 || !(fabsf(length - 1.0f) < 0.01f) || !isfinite(inside.depth)) {
                    (void)fprintf(stderr, "overlap %u in %u x%g: rc %d, way %g, depth %g\n", probe,
                                  level, (double)by[scale], rc, (double)length,
                                  (double)inside.depth);
                }
                CHECK(rc == 1 && fabsf(length - 1.0f) < 0.01f && isfinite(inside.depth));
                MoTechRay ray = {{0, 0, 0}, {0, 0, 0}, 5, 1};
                MoTechRayHit hit;
                CHECK(g_api->raycast(world, &ray, &hit) == MOTECH_ERR_INVALID);
                ray.direction = motech_vec3(NAN, 0, 0);
                CHECK(g_api->raycast(world, &ray, &hit) == MOTECH_ERR_INVALID);
                ray.direction = motech_vec3(1, 0, 0);
                CHECK(g_api->raycast(world, &ray, &hit) == 1);
                CHECK(isfinite(hit.distance) && isfinite(motech_vec3_length(hit.point)) &&
                      fabsf(motech_vec3_length(hit.normal) - 1.0f) < 0.01f);
                g_api->world_destroy(world);
            }
        }
    }
}

/* A kick at a far point turns a small body no faster than the limit, and never stops its spin. */
static void test_far_kick(uint64_t rate) {
    MoTechPhysicsWorld *world = open_sized(rate, 2, 1, 1.0e6f);
    const MoTechBodyDesc grain = {.shape = MOTECH_SHAPE_SPHERE,
                                  .motion = MOTECH_MOTION_FREE,
                                  .size = {1.0e-4f, 0, 0},
                                  .rotation = {0, 0, 0, 1},
                                  .spin = {0, 0, 5},
                                  .mass = 1.0e-6f,
                                  .group = 1,
                                  .mask = 1};
    MoTechBodyId id = 0;
    CHECK(g_api->body_create(world, &grain, &id) == MOTECH_OK);
    const MoTechVec3 point = {1.0e5f, 0, 0};
    CHECK(g_api->body_impulse(world, id, motech_vec3(0, 3.0e38f, 0), &point) == MOTECH_OK);
    MoTechBodyState state = {0};
    CHECK(g_api->body_state(world, id, &state) == MOTECH_OK);
    CHECK(fabsf(motech_vec3_length(state.spin) - 25.0f) < 0.1f);
    g_api->world_destroy(world);
}

/* The same draws on every machine. */
static float draw(uint64_t *seed, float low, float high) {
    *seed ^= *seed << 13;
    *seed ^= *seed >> 7;
    *seed ^= *seed << 17;
    return low + (high - low) * ((float)(*seed % 100000u) / 99999.0f);
}

static MoTechQuat draw_turn(uint64_t *seed) {
    const float x = draw(seed, -1, 1);
    const float y = draw(seed, -1, 1);
    const float z = draw(seed, -1, 1);
    return motech_quat_normalize(motech_quat(x, y, z, draw(seed, 0.1f, 1)));
}

static MoTechVec3 draw_place(uint64_t *seed, float reach) {
    const float x = draw(seed, -reach, reach);
    const float y = draw(seed, -reach, reach);
    return motech_vec3(x, y, draw(seed, -reach, reach));
}

/* A unit vector at right angles to `axis`. */
static MoTechVec3 draw_beside(uint64_t *seed, MoTechVec3 axis) {
    const MoTechVec3 any = motech_quat_rotate(draw_turn(seed), axis);
    const MoTechVec3 off =
        motech_vec3_sub(any, motech_vec3_scale(axis, motech_vec3_dot(any, axis)));
    return motech_vec3_length(off) > 0.01f ? motech_vec3_normalize(off) : beside(axis);
}

/* Ties a bone to its parent by drawn anchors: by a hinge below every other shoulder and hip, else
 * by one of the balls. */
static void draw_joint(uint64_t *seed, MoTechRagdollJoint joints[BONES], size_t index) {
    const MoTechRagdollJoint *upper = &joints[joints[index].parent];
    const bool arm = joints[index].parent > 0 && upper->anatomy == MOTECH_ANATOMY_SHOULDER;
    const bool leg = joints[index].parent > 0 && upper->anatomy == MOTECH_ANATOMY_HIP;
    const bool hinge = (arm || leg) && draw(seed, 0, 1) < 0.5f;
    static const uint32_t balls[] = {MOTECH_ANATOMY_SHOULDER, MOTECH_ANATOMY_HIP,
                                     MOTECH_ANATOMY_SPINE, MOTECH_ANATOMY_NECK};
    bool tied = false;
    while (!tied) {
        const MoTechVec3 anchors[2] = {draw_place(seed, 0.2f), draw_place(seed, 0.2f)};
        MoTechVec3 along = motech_quat_rotate(draw_turn(seed), motech_vec3(0, 1, 0));
        MoTechVec3 bend = draw_beside(seed, along);
        const float ball = draw(seed, 0, 3.99f);
        uint32_t anatomy = balls[(size_t)ball];
        if (hinge) {
            const MoTechQuat frame = upper->child_frame.rotation;
            along = motech_quat_rotate(frame, motech_vec3(1, 0, 0));
            bend = motech_quat_rotate(frame, motech_vec3(0, arm ? 1.0f : -1.0f, 0));
            anatomy = arm ? MOTECH_ANATOMY_ELBOW : MOTECH_ANATOMY_KNEE;
        }
        tied = tie_anchors(&joints[index], anatomy, along, bend, anchors, draw_turn(seed));
    }
}

/* Person sized skeletons with any joint frames, scattered so that their joints start torn, hold a
 * gentle drive. The torn joints go limp instead of turning the bones into NaN, and a rollback gives
 * the same bits. */
static void test_torn_drive(uint64_t rate) {
    static uint8_t state[STATE_BYTES];
    static MoTechRagdollJoint joints[BONES];
    MoTechPhysicsWorld *world = open_sized(rate, 16, 1, 15);
    uint64_t seed = 0x9e3779b97f4a7c15u;
    int broken = 0;
    for (int c = 0; c < 64; c++) {
        make_person(joints, motech_vec3(0, 1, 0), motech_vec3(0, 0, 0));
        const float spread = c % 2 == 0 ? 0.25f : 50.0f;
        for (size_t i = 0; i < BONES; i++) {
            const float radius = draw(&seed, 0.05f, 0.3f);
            const float half = draw(&seed, 0.05f, 0.3f);
            const float shape = draw(&seed, 0, 2.99f);
            joints[i].body.shape = 1u + (uint32_t)shape;
            joints[i].body.size = motech_vec3(radius, half, radius);
            joints[i].body.mass = draw(&seed, 1, 30);
            joints[i].body.position = draw_place(&seed, spread);
            joints[i].body.rotation = draw_turn(&seed);
            joints[i].parent = -1;
            if (i > 0) {
                const float parent = draw(&seed, 0, (float)i - 0.01f);
                joints[i].parent = (int32_t)parent;
            }
            joints[i].friction_torque = 0;
            if (i > 0) {
                draw_joint(&seed, joints, i);
            }
        }
        const MoTechRagdollDesc desc = {joints, BONES};
        MoTechRagdollId doll = 0;
        CHECK(g_api->ragdoll_create(world, &desc, &doll) == MOTECH_OK);
        MoTechQuat targets[BONES];
        float strengths[BONES];
        for (size_t i = 0; i < BONES; i++) {
            targets[i] = draw_turn(&seed);
            strengths[i] = 1.0f;
        }
        const MoTechRagdollDrive drive = {targets, strengths, BONES, 8.0f, 1.0f, 200.0f};
        CHECK(g_api->ragdoll_drive(world, doll, &drive) == MOTECH_OK);
        MoTechBodyId bone = 0;
        MoTechBodyState thrown = {0};
        const float drawn = draw(&seed, 0, (float)BONES - 0.01f);
        const size_t who = (size_t)drawn;
        CHECK(g_api->ragdoll_bone(world, doll, PERSON[who].name, &bone) == MOTECH_OK);
        CHECK(g_api->body_state(world, bone, &thrown) == MOTECH_OK);
        thrown.position.x = c % 4 < 2 ? 10.0f : 9.0e6f;
        CHECK(g_api->body_set_state(world, bone, &thrown) == MOTECH_OK);
        size_t size = 0;
        CHECK(g_api->state_save(world, state, sizeof(state), &size) == MOTECH_OK);
        bool finite = true;
        for (int tick = 0; tick < 64 && finite; tick++) {
            CHECK(g_api->step(world) == MOTECH_OK);
            finite = finite_doll(world, doll, BONES);
        }
        if (finite) {
            const uint64_t first = hash_of(world);
            CHECK(g_api->state_restore(world, state, size) == MOTECH_OK);
            for (int tick = 0; tick < 64; tick++) {
                CHECK(g_api->step(world) == MOTECH_OK);
            }
            CHECK(hash_of(world) == first);
        }
        broken += finite ? 0 : 1;
        CHECK(g_api->ragdoll_destroy(world, doll) == MOTECH_OK);
    }
    if (broken != 0) {
        (void)fprintf(stderr, "torn drive at %" PRIu64 " Hz: %d people broke\n", rate, broken);
    }
    CHECK(broken == 0);
    g_api->world_destroy(world);
}

/* Bodies and ragdolls made and unmade with no step between, as in a long pause or a rollback, never
 * run the engine out of room. */
static void test_churn(uint64_t rate) {
    MoTechPhysicsWorld *world = open_sized(rate, 8, 2, 15);
    static MoTechRagdollJoint joints[BONES];
    make_person(joints, motech_vec3(0, 1, 0), motech_vec3(0, 0, 0));
    const MoTechRagdollDesc desc = {joints, 2};
    for (int i = 0; i < 200; i++) {
        MoTechRagdollId doll = 0;
        MoTechBodyId body = 0;
        CHECK(g_api->ragdoll_create(world, &desc, &doll) == MOTECH_OK);
        CHECK(g_api->body_create(world, &joints[0].body, &body) == MOTECH_OK);
        CHECK(g_api->body_destroy(world, body) == MOTECH_OK);
        CHECK(g_api->ragdoll_destroy(world, doll) == MOTECH_OK);
    }
    CHECK(g_api->step(world) == MOTECH_OK);
    g_api->world_destroy(world);
}

/* A tick runs the collision steps of the config: a body let go falls g h h (1 + ... + n) in n
 * steps of h, so one step and two tell apart. A config without steps makes no world. */
static void test_collision_steps(MoTechTickRate rate, uint32_t steps) {
    constexpr float GRAVITY = -9.81f;
    constexpr float SHARE = 0.02f;
    MoTechPhysicsConfig config = {.table = MOTECH_TABLE_HEADER(MoTechPhysicsConfig),
                                  .tick_rate = rate,
                                  .gravity = {0, GRAVITY, 0},
                                  .max_bodies = 1,
                                  .threads = 1,
                                  .max_speed = MAX_SPEED,
                                  .max_spin = 25,
                                  .max_kick = 15,
                                  .rest_speed = 0.05f,
                                  .rest_seconds = 0.5f,
                                  .state_bytes = STATE_BYTES};
    MoTechPhysicsWorld *world = nullptr;
    CHECK(g_api->world_create(g_api->self, &config, &world) == MOTECH_ERR_INVALID);
    CHECK(world == nullptr);
    config.collision_steps = steps;
    CHECK(g_api->world_create(g_api->self, &config, &world) == MOTECH_OK);
    const MoTechBodyDesc ball = {.shape = MOTECH_SHAPE_SPHERE,
                                 .motion = MOTECH_MOTION_FREE,
                                 .size = {0.1f, 0, 0},
                                 .rotation = {0, 0, 0, 1},
                                 .mass = 1,
                                 .group = 1,
                                 .mask = 1};
    MoTechBodyId id = 0;
    CHECK(g_api->body_create(world, &ball, &id) == MOTECH_OK);
    CHECK(g_api->step(world) == MOTECH_OK);
    MoTechBodyState now = {0};
    CHECK(g_api->body_state(world, id, &now) == MOTECH_OK);
    const float h = (float)(1.0 / motech_tick_rate_hz(rate)) / (float)steps;
    const float fall = GRAVITY * h * h * (float)(steps * (steps + 1) / 2);
    CHECK(fabsf(now.position.y - fall) <= fabsf(fall) * SHARE);
    g_api->world_destroy(world);
}

/* A step of no length, of an endless length or out of the range of the contract makes no world. */
static void test_rates(void) {
    static const MoTechTickRate broken[] = {
        {0, MOTECH_NS_PER_SECOND},    {60, 0},         {1, 2 * MOTECH_NS_PER_SECOND},
        {1001, MOTECH_NS_PER_SECOND}, {UINT64_MAX, 1}, {1, UINT64_MAX}};
    for (size_t i = 0; i < sizeof(broken) / sizeof(broken[0]); i++) {
        MoTechPhysicsConfig config = {.table = MOTECH_TABLE_HEADER(MoTechPhysicsConfig),
                                      .tick_rate = broken[i],
                                      .max_bodies = 1,
                                      .threads = 1,
                                      .max_speed = MAX_SPEED,
                                      .max_spin = 25,
                                      .max_kick = 15,
                                      .rest_speed = 0.05f,
                                      .rest_seconds = 0.5f,
                                      .state_bytes = STATE_BYTES,
                                      .collision_steps = 1};
        MoTechPhysicsWorld *world = nullptr;
        CHECK(g_api->world_create(g_api->self, &config, &world) == MOTECH_ERR_INVALID);
        CHECK(world == nullptr);
    }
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

/* How far a resting bone may be into a floor, or the lowest one over it. A contact may stay 3 mm
 * deep, and a person falls asleep before the longest steps have worked the rest out. */
constexpr float REST_MOST = 0.006f;
/* The height of a floor over x is this times x, so 0 is flat and 0.2 is 11 degrees. */
constexpr float SLOPE = 0.2f;
constexpr size_t FALLERS = 4;

/* A floor of 12 by 12 metres in one metre squares that rises along x. */
static void add_floor(MoTechPhysicsWorld *world, float rise) {
    constexpr uint32_t SIDE = 12;
    constexpr uint32_t ROW = SIDE + 1;
    constexpr float HALF = 6.0f;
    MoTechVec3 corners[ROW * ROW];
    uint32_t indices[SIDE * SIDE * 6];
    uint16_t surfaces[SIDE * SIDE * 2] = {0};
    for (uint32_t i = 0; i < ROW * ROW; i++) {
        uint32_t row = i / ROW;
        float x = (float)(i % ROW) - HALF;
        corners[i] = motech_vec3(x, rise * x, (float)row - HALF);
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
                            .friction = 0.8f,
                            .group = 1,
                            .mask = 1};
    MoTechBodyId body = 0;
    CHECK(g_api->body_create(world, &floor, &body) == MOTECH_OK);
}

/* The distance of a point over the plane of a floor. */
static float over(MoTechVec3 p, float rise) {
    return (p.y - rise * p.x) / sqrtf(1.0f + rise * rise);
}

/* The distance of the lowest point of a bone over a floor, negative when it is in it. A box has
 * edges rounded as the plugin rounds them. */
static float clearance(const MoTechBodyDesc *body, const MoTechPose *pose, float rise) {
    const MoTechVec3 size = body->size;
    const bool box = body->shape == MOTECH_SHAPE_BOX;
    const float edge = box ? fminf(0.05f, 0.25f * fminf(size.x, fminf(size.y, size.z))) : size.x;
    float low = INFINITY;
    for (int corner = 0; corner < 8; corner++) {
        MoTechVec3 local = {0, (corner & 2) != 0 ? size.y : -size.y, 0};
        if (box) {
            local.x = (corner & 1) != 0 ? size.x - edge : edge - size.x;
            local.y += (corner & 2) != 0 ? -edge : edge;
            local.z = (corner & 4) != 0 ? size.z - edge : edge - size.z;
        }
        const MoTechVec3 at =
            motech_vec3_add(pose->position, motech_quat_rotate(pose->rotation, local));
        low = fminf(low, over(at, rise));
    }
    return low - edge;
}

/* Four people on one floor: capsules and boxes, each limp and driven. */
typedef struct Fall {
    MoTechPhysicsWorld *world;
    MoTechRagdollJoint joints[FALLERS][BONES];
    MoTechRagdollId people[FALLERS];
} Fall;

static void open_fall(Fall *f, uint64_t rate, float rise) {
    f->world = open_world_at(1, rate);
    add_floor(f->world, rise);
    for (size_t p = 0; p < FALLERS; p++) {
        const float x = 2.5f * (float)p - 3.75f;
        make_person(f->joints[p], motech_vec3(x, rise * x + 0.15f, 0),
                    motech_vec3(0, 0, p % 2 == 0 ? 1.0f : -1.0f));
        for (size_t i = 0; p >= 2 && i < BONES; i++) {
            MoTechBodyDesc *body = &f->joints[p][i].body;
            body->size = motech_vec3(body->size.x, body->size.y + body->size.x, body->size.x);
            body->shape = MOTECH_SHAPE_BOX;
        }
        MoTechRagdollDesc desc = {f->joints[p], BONES};
        CHECK(g_api->ragdoll_create(f->world, &desc, &f->people[p]) == MOTECH_OK);
        if (p % 2 == 1) {
            MoTechQuat targets[BONES];
            float strengths[BONES];
            for (size_t i = 0; i < BONES; i++) {
                targets[i] = motech_quat_identity();
                strengths[i] = 1.0f;
            }
            const MoTechRagdollDrive drive = {targets, strengths, BONES, 4.0f, 1.0f, 60.0f};
            CHECK(g_api->ragdoll_drive(f->world, f->people[p], &drive) == MOTECH_OK);
        }
    }
}

/* Steps once, keeps every bone center over the floor and returns true when all of them sleep. */
static bool fall_tick(Fall *f, float rise) {
    CHECK(g_api->step(f->world) == MOTECH_OK);
    bool rest = true;
    for (size_t p = 0; p < FALLERS; p++) {
        for (size_t i = 0; i < BONES; i++) {
            MoTechBodyId bone = 0;
            MoTechBodyState state = {0};
            CHECK(g_api->ragdoll_bone(f->world, f->people[p], PERSON[i].name, &bone) == MOTECH_OK);
            CHECK(g_api->body_state(f->world, bone, &state) == MOTECH_OK);
            CHECK(over(state.position, rise) > 0.0f);
            rest = rest && state.resting == 1;
        }
    }
    return rest;
}

/* Limp and driven people come to rest on flat and sloped triangles, no bone deeper than 6 mm, and
 * then not one bit of them moves. A state saved in the fall plays the same bits again, also in a
 * second world. */
static void test_floor_rest(uint64_t rate, float rise) {
    static Fall fall;
    static Fall twin;
    static uint8_t state[STATE_BYTES];
    open_fall(&fall, rate, rise);
    for (uint64_t tick = 0; tick < rate / 2; tick++) {
        (void)fall_tick(&fall, rise);
    }
    size_t size = 0;
    CHECK(g_api->state_save(fall.world, state, sizeof(state), &size) == MOTECH_OK);
    for (uint64_t tick = 0; tick < rate / 2; tick++) {
        (void)fall_tick(&fall, rise);
    }
    const uint64_t later = hash_of(fall.world);
    uint64_t ticks = rate;
    bool rest = false;
    while (!rest && ticks < 12 * rate) {
        rest = fall_tick(&fall, rise);
        ticks++;
    }
    CHECK(rest);
    const uint64_t hash = hash_of(fall.world);

    float deepest = 0.0f;
    float highest = -1.0f;
    for (size_t p = 0; p < FALLERS; p++) {
        MoTechPose pose[BONES];
        CHECK(g_api->ragdoll_pose(fall.world, fall.people[p], pose, BONES) == MOTECH_OK);
        float lowest = INFINITY;
        for (size_t i = 0; i < BONES; i++) {
            lowest = fminf(lowest, clearance(&fall.joints[p][i].body, &pose[i], rise));
        }
        deepest = fminf(deepest, lowest);
        highest = fmaxf(highest, lowest);
    }
    CHECK(deepest >= -REST_MOST);
    CHECK(highest <= REST_MOST);

    for (uint64_t tick = 0; tick < rate; tick++) {
        CHECK(fall_tick(&fall, rise));
    }
    CHECK(hash_of(fall.world) == hash);

    open_fall(&twin, rate, rise);
    Fall *again[] = {&fall, &twin};
    for (size_t w = 0; w < 2; w++) {
        CHECK(g_api->state_restore(again[w]->world, state, size) == MOTECH_OK);
        for (uint64_t tick = 0; tick < rate / 2; tick++) {
            (void)fall_tick(again[w], rise);
        }
        CHECK(hash_of(again[w]->world) == later);
    }
    (void)printf("floor: %" PRIu64 " Hz, slope %.1f, rest after %.2f s, deepest %.2f mm, highest "
                 "%.2f mm\n",
                 rate, (double)rise, (double)ticks / (double)rate, (double)deepest * 1000,
                 (double)highest * 1000);
    g_api->world_destroy(fall.world);
    g_api->world_destroy(twin.world);
}

/* Gives every bone of a person one velocity. A person may not start faster than a limb may. */
static void throw_person(MoTechPhysicsWorld *world, MoTechRagdollId doll, MoTechVec3 velocity) {
    for (size_t i = 0; i < BONES; i++) {
        MoTechBodyId bone = 0;
        MoTechBodyState state = {0};
        CHECK(g_api->ragdoll_bone(world, doll, PERSON[i].name, &bone) == MOTECH_OK);
        CHECK(g_api->body_state(world, bone, &state) == MOTECH_OK);
        state.velocity = velocity;
        CHECK(g_api->body_set_state(world, bone, &state) == MOTECH_OK);
    }
}

/* People thrown down at the largest speed of the world never get a bone center under the floor,
 * since their bones are swept. */
static void test_thrown_down(uint64_t rate, float rise) {
    static Fall fall;
    open_fall(&fall, rate, rise);
    for (size_t p = 0; p < FALLERS; p++) {
        throw_person(fall.world, fall.people[p], motech_vec3(0, -MAX_SPEED, 0));
    }
    for (uint64_t tick = 0; tick < rate / 2; tick++) {
        (void)fall_tick(&fall, rise);
    }
    g_api->world_destroy(fall.world);
}

/* People that hit a wall end no farther back than this, where the throw began at 0. */
constexpr float WALL_BACK = -1.0f;
constexpr int WALL_THROWS = 20;
/* The farthest that the hips of a person move that only straightens on the floor, in metres. */
constexpr float TRUNK_WAY = 1.0f;
constexpr float TRUNK_RISE = 0.3f;
constexpr float HEAVY_WAY = 1.5f;
constexpr int TRUNKS = 24;
constexpr float QUARTER = 0.78539816f; /* half of a right angle */
constexpr size_t RAISES = 6;
constexpr float RAISED_MOST = 0.35f;
/* How far a joint may give for a moment in a crash and in a free fall, in degrees. A wall stops a
 * limb within one step, so a joint gives more in a longer one. */
constexpr float WALL_GIVE = 12.0f;
constexpr float WALL_GIVE_SLOW = 32.0f;
constexpr float FREE_GIVE = 8.0f;
constexpr int THROWS = 24;
/* What the steps of the engine alone add to a person in a free fall, in m/s and kg m2/s. */
constexpr float GAIN_MOST = 0.001f;
constexpr float WHIRL_MOST = 25.0f;
constexpr int BOX_DROPS = 60;
constexpr float FLAT_LEAST = 0.995f;

/* The floor of a room and its wall across x, each of two large triangles. */
constexpr float WALL = 4.0f;

static void add_room(MoTechPhysicsWorld *world) {
    static const MoTechVec3 corners[] = {{-60, 0, -60},  {-60, 0, 60},    {60, 0, 60},
                                         {60, 0, -60},   {WALL, -1, -60}, {WALL, -1, 60},
                                         {WALL, 30, 60}, {WALL, 30, -60}};
    static const uint32_t indices[] = {0, 1, 2, 0, 2, 3, 4, 5, 6, 4, 6, 7};
    static const uint16_t surfaces[4] = {0};
    const MoTechLevelMesh mesh = {corners, indices, surfaces, 8, 4};
    MoTechMeshId id = 0;
    CHECK(g_api->mesh_create(world, &mesh, &id) == MOTECH_OK);
    const MoTechBodyDesc room = {.shape = MOTECH_SHAPE_MESH,
                                 .motion = MOTECH_MOTION_FIXED,
                                 .mesh = id,
                                 .rotation = {0, 0, 0, 1},
                                 .friction = 0.8f,
                                 .group = 1,
                                 .mask = 1};
    MoTechBodyId body = 0;
    CHECK(g_api->body_create(world, &room, &body) == MOTECH_OK);
}

/* How far the worst joint of a person is past its range, in degrees. */
static float worst_joint(const MoTechRagdollJoint joints[BONES], const MoTechPose pose[BONES]) {
    float worst = -INFINITY;
    for (size_t i = 1; i < BONES; i++) {
        worst = fmaxf(worst, past_range(&joints[i], &pose[joints[i].parent], &pose[i]));
    }
    return worst;
}

/* Turns a person as a whole around a place, and that place lands on another. */
static void turn_person(MoTechRagdollJoint joints[BONES], MoTechQuat turn, MoTechVec3 from,
                        MoTechVec3 to) {
    for (size_t i = 0; i < BONES; i++) {
        MoTechBodyDesc *body = &joints[i].body;
        const MoTechVec3 arm = motech_vec3_sub(body->position, from);
        body->position = motech_vec3_add(to, motech_quat_rotate(turn, arm));
        body->rotation = motech_quat_normalize(motech_quat_mul(turn, body->rotation));
    }
}

/* People thrown at a wall at 18 metres a second, turned any way, drop in front of it. Their joints
 * hold their range and throw nobody back from the wall. */
static void test_wall_throw(uint64_t rate) {
    uint64_t seed = 5;
    float nearest = INFINITY;
    float worst = -INFINITY;
    for (int throw = 0; throw < WALL_THROWS; throw++) {
        MoTechPhysicsWorld *world = open_world_at(1, rate);
        add_room(world);
        MoTechRagdollJoint joints[BONES];
        make_person(joints, motech_vec3(0, 0, 0), motech_vec3(0, 0, 0));
        turn_person(joints, draw_turn(&seed), motech_vec3(0, 1, 0), motech_vec3(0, 1.2f, 0));
        const MoTechRagdollDesc desc = {joints, BONES};
        MoTechRagdollId doll = 0;
        CHECK(g_api->ragdoll_create(world, &desc, &doll) == MOTECH_OK);
        throw_person(world, doll, motech_vec3(18, 8, 0));
        MoTechPose pose[BONES];
        for (uint64_t tick = 0; tick < 3 * rate; tick++) {
            CHECK(g_api->step(world) == MOTECH_OK);
            CHECK(g_api->ragdoll_pose(world, doll, pose, BONES) == MOTECH_OK);
            CHECK(pose[0].position.x < WALL);
            worst = fmaxf(worst, worst_joint(joints, pose));
        }
        nearest = fminf(nearest, pose[0].position.x);
        g_api->world_destroy(world);
    }
    (void)printf("wall: %" PRIu64 " Hz, the hips end at %.2f m or more of %.0f, the worst joint "
                 "%.1f degrees past its range\n",
                 rate, (double)nearest, (double)WALL, (double)worst);
    CHECK(nearest >= WALL_BACK);
    CHECK(worst <= (rate < 240 ? WALL_GIVE_SLOW : WALL_GIVE));
}

/* Turns a limb of a person around its joint with all that hangs on it. */
static void bend_limb(MoTechRagdollJoint joints[BONES], size_t limb, MoTechQuat turn) {
    const MoTechVec3 at = motech_vec3_add(
        joints[limb].body.position,
        motech_quat_rotate(joints[limb].body.rotation, joints[limb].child_frame.position));
    for (size_t i = limb; i < BONES && (i == limb || joints[i].parent == (int32_t)limb); i++) {
        MoTechBodyDesc *body = &joints[i].body;
        const MoTechVec3 arm = motech_vec3_sub(body->position, at);
        body->position = motech_vec3_add(at, motech_quat_rotate(turn, arm));
        body->rotation = motech_quat_normalize(motech_quat_mul(turn, body->rotation));
    }
}

/* People with a large box for a chest start on the floor, with limbs far past the ends of their
 * joints. The limbs ease back in, and nobody leaves the place or flies up from it. */
static void test_pressed_trunk(uint64_t rate) {
    uint64_t seed = 9;
    float farthest = 0;
    float highest = 0;
    float least = INFINITY;
    for (int person = 0; person < TRUNKS; person++) {
        MoTechPhysicsWorld *world = open_world_at(1, rate);
        add_floor(world, 0);
        MoTechRagdollJoint joints[BONES];
        make_person(joints, motech_vec3(0, 0, 0), motech_vec3(0, 0, 0));
        joints[1].body.shape = MOTECH_SHAPE_BOX;
        joints[1].body.size = motech_vec3(0.3f, 0.25f, 0.3f);
        for (size_t limb = 2; limb < BONES; limb++) {
            const MoTechVec3 axis = motech_vec3_normalize(draw_place(&seed, 1));
            const float half = draw(&seed, 0.5f, 1.2f);
            const MoTechVec3 part = motech_vec3_scale(axis, sinf(half));
            bend_limb(joints, limb, motech_quat(part.x, part.y, part.z, cosf(half)));
        }
        turn_person(joints, draw_turn(&seed), motech_vec3(0, 1, 0), motech_vec3(0, 0, 0));
        MoTechPose pose[BONES];
        float lowest = INFINITY;
        for (size_t i = 0; i < BONES; i++) {
            pose[i] = (MoTechPose){joints[i].body.position, joints[i].body.rotation};
            lowest = fminf(lowest, clearance(&joints[i].body, &pose[i], 0));
        }
        least = fminf(least, worst_joint(joints, pose));
        turn_person(joints, motech_quat_identity(), motech_vec3(0, lowest, 0),
                    motech_vec3(0, 0, 0));
        const MoTechRagdollDesc desc = {joints, BONES};
        MoTechRagdollId doll = 0;
        CHECK(g_api->ragdoll_create(world, &desc, &doll) == MOTECH_OK);
        const MoTechVec3 began = joints[0].body.position;
        for (uint64_t tick = 0; tick < 2 * rate; tick++) {
            CHECK(g_api->step(world) == MOTECH_OK);
            CHECK(g_api->ragdoll_pose(world, doll, pose, BONES) == MOTECH_OK);
            const float x = pose[0].position.x - began.x;
            const float z = pose[0].position.z - began.z;
            farthest = fmaxf(farthest, sqrtf(x * x + z * z));
            highest = fmaxf(highest, pose[0].position.y - began.y);
        }
        g_api->world_destroy(world);
    }
    (void)printf("trunk: %" PRIu64 " Hz, a joint starts %.0f degrees out or more, the hips move "
                 "%.2f m and rise %.2f m at most\n",
                 rate, (double)least, (double)farthest, (double)highest);
    CHECK(least >= 30);
    CHECK(farthest <= TRUNK_WAY && highest <= TRUNK_RISE);
}

/* A limp person lies on its back with an arm or a leg straight up, a little to a side. No limb
 * stays up there. */
static void test_raised_limb(uint64_t rate) {
    static const size_t limbs[] = {3, 5, 7, 9};
    float highest = 0;
    for (size_t n = 0; n < 4 * RAISES; n++) {
        const size_t limb = limbs[n % 4];
        MoTechPhysicsWorld *world = open_world_at(1, rate);
        add_floor(world, 0);
        MoTechRagdollJoint joints[BONES];
        make_person(joints, motech_vec3(0, 0, 0), motech_vec3(0, 0, 0));
        const bool arm = limb < 7;
        const MoTechQuat up =
            arm ? basis(motech_vec3(0, 0, limb == 3 ? 1.0f : -1.0f), motech_vec3(0, 1, 0))
                : motech_quat(-sinf(QUARTER), 0, 0, cosf(QUARTER));
        const float lean = 0.1f * ((float)(n / 4) - 0.5f * (float)(RAISES - 1)); /* to a side */
        const MoTechQuat side = {0, sinf(lean / 2), 0, cosf(lean / 2)};
        bend_limb(joints, limb, motech_quat_mul(side, up));
        for (size_t i = 1; i < BONES; i++) {
            joints[i].friction_torque = 0.5f; /* less than the weight of a leaning limb */
        }
        const MoTechQuat back = {-sinf(QUARTER), 0, 0, cosf(QUARTER)};
        turn_person(joints, back, motech_vec3(0, 1, 0), motech_vec3(0, 0.16f, 0));
        CHECK(joints[limb + 1].body.position.y > 0.5f);
        const MoTechRagdollDesc desc = {joints, BONES};
        MoTechRagdollId doll = 0;
        CHECK(g_api->ragdoll_create(world, &desc, &doll) == MOTECH_OK);
        MoTechPose pose[BONES] = {0};
        for (uint64_t tick = 0; tick < 3 * rate; tick++) {
            CHECK(g_api->step(world) == MOTECH_OK);
        }
        CHECK(g_api->ragdoll_pose(world, doll, pose, BONES) == MOTECH_OK);
        highest = fmaxf(highest, pose[limb + 1].position.y);
        g_api->world_destroy(world);
    }
    (void)printf("raised limbs: %" PRIu64 " Hz, the end of one is %.2f m up after 3 s at most\n",
                 rate, (double)highest);
    CHECK(highest <= RAISED_MOST);
}

/* A frame of a table, whose numbers are rounded, with a turn of length 1. */
static MoTechPose clean(MoTechPose frame) {
    return (MoTechPose){frame.position, motech_quat_normalize(frame.rotation)};
}

/* A body with nearly all of its weight in its chest falls onto a pelvis that weighs next to
 * nothing, with a foot in the floor. A turn at its waist swings that weight, and the floor answers.
 * It falls over and never rises. */
static void test_heavy_trunk(uint64_t rate) {
    MoTechPhysicsWorld *world = open_world_at(1, rate);
    add_room(world);
    MoTechRagdollJoint joints[HEAVY_BONES];
    for (size_t i = 0; i < HEAVY_BONES; i++) {
        const HeavyBone *bone = &HEAVY_TRUNK[i];
        joints[i] = (MoTechRagdollJoint){
            .bone = bone->name,
            .parent = bone->parent,
            .body = {.shape = MOTECH_SHAPE_BOX,
                     .motion = MOTECH_MOTION_FREE,
                     .size = bone->half,
                     .position = motech_vec3_sub(bone->at, motech_vec3(6, 0, 0)),
                     .rotation = motech_quat_normalize(bone->turned),
                     .velocity = bone->velocity,
                     .spin = bone->spin,
                     .mass = bone->mass,
                     .friction = 0.8f,
                     .damping = 0.1f,
                     .spin_damping = 0.3f,
                     .group = 1,
                     .mask = 1,
                     .fast = 1}};
        if (bone->parent < 0) {
            continue;
        }
        const bool hinge =
            bone->anatomy == MOTECH_ANATOMY_KNEE || bone->anatomy == MOTECH_ANATOMY_ELBOW;
        joints[i].kind = hinge ? MOTECH_JOINT_HINGE : MOTECH_JOINT_BALL;
        joints[i].anatomy = bone->anatomy;
        joints[i].parent_frame = clean(bone->parent_frame);
        joints[i].child_frame = clean(bone->child_frame);
        joints[i].bend = motech_vec3_normalize(bone->bend);
        joints[i].bend_min = bone->limits[0];
        joints[i].bend_max = bone->limits[1];
        joints[i].side_min = bone->limits[2];
        joints[i].side_max = bone->limits[3];
        joints[i].twist = bone->limits[4];
        joints[i].friction_torque = 0.5f;
    }
    const MoTechRagdollDesc desc = {joints, HEAVY_BONES};
    MoTechRagdollId doll = 0;
    CHECK(g_api->ragdoll_create(world, &desc, &doll) == MOTECH_OK);
    float highest = 0;
    float farthest = 0;
    MoTechPose pose[HEAVY_BONES] = {0};
    for (uint64_t tick = 0; tick < 3 * rate; tick++) {
        CHECK(g_api->step(world) == MOTECH_OK);
        CHECK(g_api->ragdoll_pose(world, doll, pose, HEAVY_BONES) == MOTECH_OK);
        const MoTechVec3 way = motech_vec3_sub(pose[7].position, joints[7].body.position);
        highest = fmaxf(highest, way.y);
        farthest = fmaxf(farthest, sqrtf(way.x * way.x + way.z * way.z));
    }
    (void)printf("heavy trunk: %" PRIu64 " Hz, the chest rises %.2f m and moves %.2f m\n", rate,
                 (double)highest, (double)farthest);
    CHECK(highest <= TRUNK_RISE);
    CHECK(farthest <= HEAVY_WAY);
    g_api->world_destroy(world);
}

/* The mass of a bone and its inertia about the axes of its body, as the engine balanced them. */
typedef struct Heft {
    float mass;
    float about[3];
} Heft;

/* Asks the engine by small pushes on a person that nothing else moves. */
static void weigh(MoTechPhysicsWorld *world, MoTechRagdollId doll, Heft out[BONES]) {
    constexpr float PUSH = 0.05f;
    constexpr float ARM = 0.1f;
    static const MoTechVec3 axes[3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    for (size_t i = 0; i < BONES; i++) {
        MoTechBodyId bone = 0;
        MoTechBodyState was = {0};
        MoTechBodyState is = {0};
        CHECK(g_api->ragdoll_bone(world, doll, PERSON[i].name, &bone) == MOTECH_OK);
        CHECK(g_api->body_state(world, bone, &was) == MOTECH_OK);
        CHECK(g_api->body_impulse(world, bone, motech_vec3(1, 0, 0), nullptr) == MOTECH_OK);
        CHECK(g_api->body_state(world, bone, &is) == MOTECH_OK);
        out[i].mass = 1.0f / (is.velocity.x - was.velocity.x);
        for (size_t a = 0; a < 3; a++) {
            const MoTechVec3 axis = motech_quat_rotate(was.rotation, axes[a]);
            const MoTechVec3 arm = motech_quat_rotate(was.rotation, axes[(a + 1) % 3]);
            const MoTechVec3 way = motech_quat_rotate(was.rotation, axes[(a + 2) % 3]);
            const MoTechVec3 at = motech_vec3_add(was.position, motech_vec3_scale(arm, ARM));
            const float before = motech_vec3_dot(is.spin, axis);
            CHECK(g_api->body_impulse(world, bone, motech_vec3_scale(way, PUSH), &at) == MOTECH_OK);
            CHECK(g_api->body_state(world, bone, &is) == MOTECH_OK);
            out[i].about[a] = PUSH * ARM / (motech_vec3_dot(is.spin, axis) - before);
        }
    }
}

/* What a person carries as a whole. */
typedef struct Carried {
    MoTechVec3 speed; /* of its center of mass */
    MoTechVec3 whirl; /* the angular momentum about that center */
} Carried;

static Carried carried_by(MoTechPhysicsWorld *world, MoTechRagdollId doll, const Heft heft[BONES]) {
    MoTechBodyState states[BONES] = {0};
    MoTechVec3 center = {0, 0, 0};
    Carried sum = {{0, 0, 0}, {0, 0, 0}};
    float mass = 0;
    for (size_t i = 0; i < BONES; i++) {
        MoTechBodyId bone = 0;
        CHECK(g_api->ragdoll_bone(world, doll, PERSON[i].name, &bone) == MOTECH_OK);
        CHECK(g_api->body_state(world, bone, &states[i]) == MOTECH_OK);
        mass += heft[i].mass;
        center = motech_vec3_add(center, motech_vec3_scale(states[i].position, heft[i].mass));
        sum.speed = motech_vec3_add(sum.speed, motech_vec3_scale(states[i].velocity, heft[i].mass));
    }
    center = motech_vec3_scale(center, 1 / mass);
    sum.speed = motech_vec3_scale(sum.speed, 1 / mass);
    for (size_t i = 0; i < BONES; i++) {
        const MoTechQuat turn = states[i].rotation;
        const MoTechVec3 arm = motech_vec3_sub(states[i].position, center);
        const MoTechVec3 speed = motech_vec3_sub(states[i].velocity, sum.speed);
        const MoTechVec3 spin = motech_quat_rotate(motech_quat_inverse(turn), states[i].spin);
        const MoTechVec3 own = {heft[i].about[0] * spin.x, heft[i].about[1] * spin.y,
                                heft[i].about[2] * spin.z};
        sum.whirl = motech_vec3_add(
            sum.whirl,
            motech_vec3_add(motech_vec3_scale(motech_vec3_cross(arm, speed), heft[i].mass),
                            motech_quat_rotate(turn, own)));
    }
    return sum;
}

/* In a free fall nothing but the weight changes the speed of the center of mass, and nothing
 * changes the angular momentum, however hard the limbs fly against the ends of their joints. */
static void test_momentum(uint64_t rate) {
    uint64_t seed = 7;
    float gained = 0;
    float whirled = 0;
    float worst = -INFINITY;
    for (int throw = 0; throw < THROWS; throw++) {
        MoTechPhysicsWorld *world = open_world_at(1, rate);
        MoTechRagdollJoint joints[BONES];
        make_person(joints, motech_vec3(0, 0, 0), motech_vec3(0, 0, 0));
        for (size_t i = 0; i < BONES; i++) {
            joints[i].body.damping = 0;
            joints[i].body.spin_damping = 0;
        }
        const MoTechRagdollDesc desc = {joints, BONES};
        MoTechRagdollId doll = 0;
        CHECK(g_api->ragdoll_create(world, &desc, &doll) == MOTECH_OK);
        Heft heft[BONES];
        weigh(world, doll, heft);
        for (size_t i = 1; i < BONES; i++) {
            MoTechBodyId bone = 0;
            const float push = 8.0f * heft[i].mass;
            CHECK(g_api->ragdoll_bone(world, doll, PERSON[i].name, &bone) == MOTECH_OK);
            CHECK(g_api->body_impulse(world, bone, draw_place(&seed, push), nullptr) == MOTECH_OK);
        }
        CHECK(g_api->step(world) == MOTECH_OK);
        const Carried first = carried_by(world, doll, heft);
        for (uint64_t tick = 1; tick <= rate / 2; tick++) {
            CHECK(g_api->step(world) == MOTECH_OK);
            const Carried now = carried_by(world, doll, heft);
            const MoTechVec3 fell = {0, -9.81f * (float)tick / (float)rate, 0};
            const MoTechVec3 speed = motech_vec3_sub(now.speed, motech_vec3_add(first.speed, fell));
            gained = fmaxf(gained, motech_vec3_length(speed));
            whirled = fmaxf(whirled, motech_vec3_length(motech_vec3_sub(now.whirl, first.whirl)));
            MoTechPose pose[BONES];
            CHECK(g_api->ragdoll_pose(world, doll, pose, BONES) == MOTECH_OK);
            worst = fmaxf(worst, worst_joint(joints, pose));
        }
        g_api->world_destroy(world);
    }
    (void)printf("momentum: %" PRIu64 " Hz, the center gains %.4f m/s and the body %.3f kg m2/s, "
                 "the worst joint %.1f degrees past its range\n",
                 rate, (double)gained, (double)whirled, (double)worst);
    CHECK(gained <= GAIN_MOST);
    CHECK(whirled <= WHIRL_MOST);
    CHECK(worst <= FREE_GIVE);
}

/* How upright the most upright axis of a turned body stands, 1 when it lies flat on a side. */
static float flatness(MoTechQuat turn) {
    const float x = fabsf(motech_quat_rotate(turn, motech_vec3(1, 0, 0)).y);
    const float y = fabsf(motech_quat_rotate(turn, motech_vec3(0, 1, 0)).y);
    const float z = fabsf(motech_quat_rotate(turn, motech_vec3(0, 0, 1)).y);
    return fmaxf(x, fmaxf(y, z));
}

/* A loose box of 12 by 41 by 33 cm falls asleep flat on a side, however it was dropped. */
static void test_loose_box(uint64_t rate) {
    uint64_t seed = 11;
    float least = 1;
    float highest = -INFINITY;
    int leaning = 0;
    for (int drop = 0; drop < BOX_DROPS; drop++) {
        MoTechPhysicsWorld *world = open_world_at(1, rate);
        add_room(world);
        const MoTechBodyDesc box = {.shape = MOTECH_SHAPE_BOX,
                                    .motion = MOTECH_MOTION_FREE,
                                    .size = {0.06f, 0.205f, 0.165f},
                                    .position = {-20, 0.4f + draw(&seed, 0, 3), 0},
                                    .rotation = draw_turn(&seed),
                                    .velocity = draw_place(&seed, 4),
                                    .spin = draw_place(&seed, 6),
                                    .mass = 6,
                                    .friction = 0.8f,
                                    .bounce = 0.35f,
                                    .damping = 0.05f,
                                    .spin_damping = 0.2f,
                                    .group = 1,
                                    .mask = 1,
                                    .fast = 1};
        MoTechBodyId id = 0;
        CHECK(g_api->body_create(world, &box, &id) == MOTECH_OK);
        MoTechBodyState state = {0};
        for (uint64_t tick = 0; tick < 12 * rate && state.resting == 0; tick++) {
            CHECK(g_api->step(world) == MOTECH_OK);
            CHECK(g_api->body_state(world, id, &state) == MOTECH_OK);
        }
        CHECK(state.resting == 1);
        const float flat = flatness(state.rotation);
        const MoTechPose pose = {state.position, state.rotation};
        leaning += flat < FLAT_LEAST ? 1 : 0;
        least = fminf(least, flat);
        highest = fmaxf(highest, fabsf(clearance(&box, &pose, 0)));
        g_api->world_destroy(world);
    }
    (void)printf("box: %" PRIu64 " Hz, %d of %d fell asleep leaning, the worst at %.4f, the lowest "
                 "skin at most %.2f mm off the floor\n",
                 rate, leaning, BOX_DROPS, (double)least, (double)highest * 1000);
    CHECK(leaning == 0);
    CHECK(highest <= REST_MOST);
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
    CHECK(play_blast(1) == play_blast(THREADS));
    test_rollback(1);
    test_rollback(THREADS);
    test_proof();
    test_carnage(37);
    test_carnage(984);
    test_scratch(37);
    test_scratch(984);
    test_refusals();
    test_extremes(37);
    test_extremes(984);
    test_far(37);
    test_far(984);
    test_set_after_move(37);
    test_set_after_move(984);
    test_spoiled_state(37);
    test_spoiled_state(984);
    test_engine_section(37);
    test_engine_section(984);
    test_rates();
    test_collision_steps((MoTechTickRate){30, MOTECH_NS_PER_SECOND}, 2);
    test_collision_steps((MoTechTickRate){60000, 1001 * MOTECH_NS_PER_SECOND}, 1);
    test_grounded_profile(60);
    test_grounded_profile(240);
    static const uint64_t floors[] = {30, 50, 60};
    for (size_t r = 0; r < sizeof(floors) / sizeof(floors[0]); r++) {
        const uint64_t rate = floors[r];
        const float rises[] = {0, SLOPE};
        for (size_t i = 0; i < 2; i++) {
            const clock_t before = clock();
            test_floor_rest(rate, rises[i]);
            const clock_t between = clock();
            test_thrown_down(rate, rises[i]);
            (void)printf("floor: %" PRIu64 " Hz, rest %.0f ms and thrown %.0f ms of CPU\n", rate,
                         (double)(between - before) * 1000 / CLOCKS_PER_SEC,
                         (double)(clock() - between) * 1000 / CLOCKS_PER_SEC);
        }
    }
    static const uint64_t steady[] = {60, 240};
    for (size_t i = 0; i < 2; i++) {
        test_wall_throw(steady[i]);
        test_pressed_trunk(steady[i]);
        test_heavy_trunk(steady[i]);
        test_raised_limb(steady[i]);
        test_momentum(steady[i]);
        test_loose_box(steady[i]);
    }
    static const uint64_t odd[] = {1, 37, 984};
    for (size_t i = 0; i < sizeof(odd) / sizeof(odd[0]); i++) {
        test_bone_range(odd[i]);
        test_hostile_ragdolls(odd[i]);
        test_crowd(odd[i]);
        test_hostile_queries(odd[i]);
        test_far_kick(odd[i]);
        test_churn(odd[i]);
        test_torn_drive(odd[i]);
    }
    motech_jolt_destroy(plugin);
    (void)printf("test_jolt: %d checks, %d failed\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
