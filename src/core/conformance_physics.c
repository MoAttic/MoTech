#include "motech/conformance.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "conformance_toy.h"
#include "motech/ragdoll_anatomy.h"

/**
 * @module Checks a Physics plugin table with flight, level, ragdoll, drive and rollback scenarios.
 * A plugin with a saved state MUST replay a death to the same hash.
 */

constexpr uint64_t RATE = 64;      /* steps per second, a power of two keeps the sums exact */
constexpr uint64_t SLOW_RATE = 37; /* a flight also runs at rates with an inexact step */
constexpr uint64_t UNEVEN_RATE = 984;
constexpr size_t STATE_BYTES = 1048576;
constexpr float MASS = 2.0f;
constexpr float RADIUS = 0.5f;
constexpr float PUSH = 4.0f;
constexpr float MAX_KICK = 15.0f;
constexpr float HUGE_PUSH = 1.0e6f;
constexpr float CLOSE = 1.0e-3f;
constexpr float SOFT = 0.05f; /* a resting body may sink this far */
constexpr float FAR_AWAY = 50.0f;
constexpr float GRAVITY = -10.0f;
constexpr uint32_t BODIES = 64;
constexpr uint32_t RAGDOLLS = 4;
constexpr float SPEED_LIMIT = 25.0f; /* of the velocity and of the spin */
constexpr float REST_SPEED = 0.05f;
constexpr float RAY_START = 4.0f; /* how far before or above its target a ray begins */
constexpr float QUARTER = 0.25f;
constexpr float DROP_HEIGHT = 3.0f;
constexpr float ASIDE = 0.1f; /* a small step off the middle, so a fall is not balanced */
constexpr uint32_t CORNERS = 4;
constexpr int FLIGHT_STEPS = 8;
constexpr int REPLAY_STEPS = 24;
constexpr int FALL_STEPS = 192;
constexpr int DRIVE_STEPS = 64;
constexpr uint16_t SURFACE = 7;
constexpr float FLOOR_HALF = 10.0f;
constexpr float BONE_RADIUS = 0.1f;
constexpr float BONE_GAP = 0.5f;
constexpr size_t BONES = 3;
constexpr float FOLD_SIN = 0.90929743f; /* each end begins turned by two radians */
constexpr float FOLD_COS = -0.41614684f;
constexpr float FOLD_HALF_SIN = 0.84147098f;
constexpr float FOLD_HALF_COS = 0.54030231f;
constexpr int FOLD_STEPS = 32;
constexpr float DRIVE_HERTZ = 8.0f;
constexpr float DRIVE_TORQUE = 100.0f;
constexpr float DRIVE_SIN = 0.24740396f; /* the target turns by half a radian */
constexpr float DRIVE_COS = 0.96891242f;
constexpr float DRIVE_CLOSE = 0.998f; /* of the dot product, about a tenth of a radian */

#define EXPECT_PHYSICS(r, cond) motech_toy_expect((r), (cond), #cond, __LINE__)

/** One plugin under test with a fresh world. */
typedef struct Bench {
    MoTechConformance *report;
    const MoTechPhysicsApi *api;
    MoTechPhysicsWorld *world;
    uint64_t rate; /* steps per second of the next world */
} Bench;

/** True when two numbers are closer than eps. */
static bool near(float a, float b, float eps) {
    return fabsf(a - b) <= eps;
}

/** The settings of every world of the check. */
static MoTechPhysicsConfig bench_config(const MoTechPhysicsApi *api, float gravity) {
    bool saves = (api->capabilities & MOTECH_PHYSICS_CAP_SAVE_STATE) != 0;
    return (MoTechPhysicsConfig){.table = MOTECH_TABLE_HEADER(MoTechPhysicsConfig),
                                 .tick_rate = {RATE, MOTECH_NS_PER_SECOND},
                                 .gravity = {0, gravity, 0},
                                 .max_bodies = BODIES,
                                 .max_ragdolls = RAGDOLLS,
                                 .threads = 1,
                                 .max_speed = SPEED_LIMIT,
                                 .max_spin = SPEED_LIMIT,
                                 .max_kick = MAX_KICK,
                                 .rest_speed = REST_SPEED,
                                 .rest_seconds = 0.5f,
                                 .state_bytes = saves ? STATE_BYTES : 0,
                                 .collision_steps = 1};
}

/** Opens a world, or reports the failure and returns false. */
static bool bench_open(Bench *b, float gravity) {
    MoTechPhysicsConfig config = bench_config(b->api, gravity);
    config.tick_rate.ticks = b->rate;
    b->world = nullptr;
    int rc = b->api->world_create(b->api->self, &config, &b->world);
    EXPECT_PHYSICS(b->report, rc == MOTECH_OK && b->world != nullptr);
    return rc == MOTECH_OK && b->world != nullptr;
}

/** Runs steps and reports a step that failed. */
static void bench_run(const Bench *b, int steps) {
    int bad = 0;
    for (int i = 0; i < steps; i++) {
        bad += b->api->step(b->world) == MOTECH_OK ? 0 : 1;
    }
    EXPECT_PHYSICS(b->report, bad == 0);
}

/** A sphere without friction or damping, so its flight can be computed. */
static MoTechBodyDesc ball(uint32_t motion, MoTechVec3 position, float radius) {
    return (MoTechBodyDesc){.shape = MOTECH_SHAPE_SPHERE,
                            .motion = motion,
                            .size = {radius, 0, 0},
                            .position = position,
                            .rotation = {0, 0, 0, 1},
                            .mass = motion == MOTECH_MOTION_FREE ? MASS : 0.0f,
                            .group = 1,
                            .mask = 1};
}

/** Settings and bodies that every plugin refuses. */
static void check_refusals(const Bench *b) {
    const MoTechPhysicsApi *api = b->api;
    MoTechPhysicsConfig config = bench_config(api, 0.0f);
    config.table.abi_version = 0;
    MoTechPhysicsWorld *none = nullptr;
    EXPECT_PHYSICS(b->report,
                   api->world_create(api->self, &config, &none) == MOTECH_ERR_VERSION && !none);
    config = bench_config(api, 0.0f);
    config.max_kick = 0.0f;
    EXPECT_PHYSICS(b->report,
                   api->world_create(api->self, &config, &none) == MOTECH_ERR_INVALID && !none);

    MoTechBodyId id = 0;
    MoTechBodyDesc bad = ball(MOTECH_MOTION_FREE, motech_vec3(0, 0, 0), RADIUS);
    bad.mass = 0.0f;
    EXPECT_PHYSICS(b->report, api->body_create(b->world, &bad, &id) == MOTECH_ERR_INVALID);
    bad = ball(MOTECH_MOTION_FREE, motech_vec3(0, 0, 0), RADIUS);
    bad.rotation = motech_quat(0, 0, 0, 0);
    EXPECT_PHYSICS(b->report, api->body_create(b->world, &bad, &id) == MOTECH_ERR_INVALID);
    MoTechBodyState state;
    EXPECT_PHYSICS(b->report,
                   id == 0 && api->body_state(b->world, id, &state) == MOTECH_ERR_NOT_FOUND);
}

/** A gravity, body, matter or push that is no number is refused and leaves nothing behind. */
static void check_bad_numbers(const Bench *b) {
    const MoTechPhysicsApi *api = b->api;
    MoTechPhysicsConfig config = bench_config(api, NAN);
    MoTechPhysicsWorld *none = nullptr;
    EXPECT_PHYSICS(b->report,
                   api->world_create(api->self, &config, &none) == MOTECH_ERR_INVALID && !none);
    const MoTechBodyDesc good = ball(MOTECH_MOTION_FREE, motech_vec3(0, 0, 0), RADIUS);
    enum { BAD_PLACE, BAD_SPEED, BAD_TURN, BAD_MASS, BAD_BODIES };
    MoTechBodyDesc bad[BAD_BODIES] = {good, good, good, good};
    bad[BAD_PLACE].position.x = NAN;
    bad[BAD_SPEED].velocity.y = INFINITY;
    bad[BAD_TURN].rotation.w = NAN;
    bad[BAD_MASS].mass = NAN;
    MoTechBodyId id = 0;
    for (size_t i = 0; i < BAD_BODIES; i++) {
        EXPECT_PHYSICS(b->report, api->body_create(b->world, &bad[i], &id) == MOTECH_ERR_INVALID);
    }
    MoTechOverlap over = {0};
    EXPECT_PHYSICS(b->report, api->overlap(b->world, &bad[BAD_PLACE], &over) == MOTECH_ERR_INVALID);
    EXPECT_PHYSICS(b->report, id == 0);

    EXPECT_PHYSICS(b->report, api->body_create(b->world, &good, &id) == MOTECH_OK);
    const MoTechBodyMatter matter = {.mass = NAN};
    EXPECT_PHYSICS(b->report, api->body_set_matter(b->world, id, &matter) == MOTECH_ERR_INVALID);
    const MoTechRay ray = {{-RAY_START, 0, 0}, {1, 0, 0}, FAR_AWAY, 1};
    MoTechRay lost = ray;
    lost.origin.x = NAN;
    MoTechRayHit hit = {0};
    EXPECT_PHYSICS(b->report, motech_physics_hit_impulse(api, b->world, &ray, NAN, &hit) ==
                                  MOTECH_ERR_INVALID);
    EXPECT_PHYSICS(b->report, motech_physics_hit_impulse(api, b->world, &lost, PUSH, &hit) ==
                                  MOTECH_ERR_INVALID);
    MoTechBodyState state = {0};
    EXPECT_PHYSICS(b->report, api->body_state(b->world, id, &state) == MOTECH_OK);
    EXPECT_PHYSICS(b->report, state.velocity.x == 0.0f);
}

/** A push or a pose that is no number is refused and moves nothing. */
static void check_bad_motion(const Bench *b) {
    const MoTechPhysicsApi *api = b->api;
    const MoTechBodyDesc free_ball = ball(MOTECH_MOTION_FREE, motech_vec3(0, 0, 0), RADIUS);
    const MoTechBodyDesc lift_ball = ball(MOTECH_MOTION_MOVED, motech_vec3(0, FAR_AWAY, 0), RADIUS);
    MoTechBodyId id = 0;
    MoTechBodyId lift = 0;
    EXPECT_PHYSICS(b->report, api->body_create(b->world, &free_ball, &id) == MOTECH_OK);
    EXPECT_PHYSICS(b->report, api->body_create(b->world, &lift_ball, &lift) == MOTECH_OK);
    const MoTechVec3 push = motech_vec3(PUSH, 0, 0);
    const MoTechVec3 nowhere = motech_vec3(NAN, 0, 0);
    const MoTechVec3 endless = motech_vec3(0, INFINITY, 0);
    EXPECT_PHYSICS(b->report,
                   api->body_impulse(b->world, id, nowhere, nullptr) == MOTECH_ERR_INVALID);
    EXPECT_PHYSICS(b->report,
                   api->body_impulse(b->world, id, endless, nullptr) == MOTECH_ERR_INVALID);
    EXPECT_PHYSICS(b->report,
                   api->body_impulse(b->world, id, push, &nowhere) == MOTECH_ERR_INVALID);
    MoTechPose lost = {{NAN, FAR_AWAY, 0}, {0, 0, 0, 1}};
    EXPECT_PHYSICS(b->report, api->body_move(b->world, lift, &lost) == MOTECH_ERR_INVALID);
    lost = (MoTechPose){{0, FAR_AWAY, 0}, {0, 0, 0, NAN}};
    EXPECT_PHYSICS(b->report, api->body_move(b->world, lift, &lost) == MOTECH_ERR_INVALID);
    MoTechBodyState state = {0};
    EXPECT_PHYSICS(b->report, api->body_state(b->world, id, &state) == MOTECH_OK);
    EXPECT_PHYSICS(b->report, state.velocity.x == 0.0f && state.velocity.y == 0.0f);
}

/** A state with resting 1 puts a body to sleep, which gravity leaves alone until it is woken. */
static void check_sleep(const Bench *b) {
    const MoTechPhysicsApi *api = b->api;
    const MoTechBodyDesc desc = ball(MOTECH_MOTION_FREE, motech_vec3(0, FAR_AWAY, 0), RADIUS);
    MoTechBodyId id = 0;
    EXPECT_PHYSICS(b->report, api->body_create(b->world, &desc, &id) == MOTECH_OK);
    bench_run(b, FLIGHT_STEPS);
    MoTechBodyState state = {0};
    EXPECT_PHYSICS(b->report, api->body_state(b->world, id, &state) == MOTECH_OK);
    state.resting = 2;
    EXPECT_PHYSICS(b->report, api->body_set_state(b->world, id, &state) == MOTECH_ERR_INVALID);
    state.resting = 1;
    EXPECT_PHYSICS(b->report, api->body_set_state(b->world, id, &state) == MOTECH_OK);
    const float height = state.position.y;
    bench_run(b, FLIGHT_STEPS);
    EXPECT_PHYSICS(b->report, api->body_state(b->world, id, &state) == MOTECH_OK);
    EXPECT_PHYSICS(b->report, state.resting == 1 && state.velocity.y == 0.0f);
    EXPECT_PHYSICS(b->report, state.position.y == height);
    state.resting = 0;
    EXPECT_PHYSICS(b->report, api->body_set_state(b->world, id, &state) == MOTECH_OK);
    bench_run(b, FLIGHT_STEPS);
    EXPECT_PHYSICS(b->report, api->body_state(b->world, id, &state) == MOTECH_OK);
    EXPECT_PHYSICS(b->report, state.resting == 0 && state.position.y < height);
}

/** A flight covers the way of the rate that its world was made with. */
static void check_rate(const Bench *b) {
    const MoTechPhysicsApi *api = b->api;
    const MoTechBodyDesc desc = ball(MOTECH_MOTION_FREE, motech_vec3(0, 0, 0), RADIUS);
    MoTechBodyId id = 0;
    EXPECT_PHYSICS(b->report, api->body_create(b->world, &desc, &id) == MOTECH_OK);
    EXPECT_PHYSICS(b->report,
                   api->body_impulse(b->world, id, motech_vec3(PUSH, 0, 0), nullptr) == MOTECH_OK);
    bench_run(b, FLIGHT_STEPS);
    MoTechBodyState state = {0};
    EXPECT_PHYSICS(b->report, api->body_state(b->world, id, &state) == MOTECH_OK);
    const float way = PUSH / MASS * (float)FLIGHT_STEPS / (float)b->rate;
    EXPECT_PHYSICS(b->report, near(state.position.x, way, CLOSE));
}

/** Impulse over mass, equal bodies, the limit of a push, and a body that is gone. */
static void check_flight(const Bench *b) {
    const MoTechPhysicsApi *api = b->api;
    MoTechBodyDesc desc = ball(MOTECH_MOTION_FREE, motech_vec3(0, 0, 0), RADIUS);
    desc.mask = 0; /* the twins stand in one place and must not touch */
    MoTechBodyId one = 0;
    MoTechBodyId two = 0;
    EXPECT_PHYSICS(b->report, api->body_create(b->world, &desc, &one) == MOTECH_OK);
    EXPECT_PHYSICS(b->report, api->body_create(b->world, &desc, &two) == MOTECH_OK);
    EXPECT_PHYSICS(b->report, one != 0 && two != 0 && one != two);
    MoTechVec3 push = motech_vec3(PUSH, 0, 0);
    EXPECT_PHYSICS(b->report, api->body_impulse(b->world, one, push, nullptr) == MOTECH_OK);
    EXPECT_PHYSICS(b->report, api->body_impulse(b->world, two, push, nullptr) == MOTECH_OK);
    MoTechBodyState s1 = {0};
    MoTechBodyState s2 = {0};
    EXPECT_PHYSICS(b->report, api->body_state(b->world, one, &s1) == MOTECH_OK);
    EXPECT_PHYSICS(b->report, near(s1.velocity.x, PUSH / MASS, CLOSE) && s1.position.x == 0.0f);
    bench_run(b, FLIGHT_STEPS);
    EXPECT_PHYSICS(b->report, api->body_state(b->world, one, &s1) == MOTECH_OK);
    EXPECT_PHYSICS(b->report, api->body_state(b->world, two, &s2) == MOTECH_OK);
    EXPECT_PHYSICS(b->report, s1.position.x == s2.position.x && s1.velocity.x == s2.velocity.x);
    float way = PUSH / MASS * (float)FLIGHT_STEPS / (float)RATE;
    EXPECT_PHYSICS(b->report, near(s1.position.x, way, CLOSE));

    push = motech_vec3(0, HUGE_PUSH, 0);
    EXPECT_PHYSICS(b->report, api->body_impulse(b->world, one, push, nullptr) == MOTECH_OK);
    EXPECT_PHYSICS(b->report, api->body_state(b->world, one, &s1) == MOTECH_OK);
    EXPECT_PHYSICS(b->report, near(s1.velocity.y, MAX_KICK, CLOSE));
    EXPECT_PHYSICS(b->report, api->body_destroy(b->world, one) == MOTECH_OK);
    EXPECT_PHYSICS(b->report, api->body_destroy(b->world, one) == MOTECH_ERR_NOT_FOUND);
    MoTechBodyId next = 0;
    EXPECT_PHYSICS(b->report, api->body_create(b->world, &desc, &next) == MOTECH_OK && next != one);
    EXPECT_PHYSICS(b->report, api->body_state(b->world, one, &s1) == MOTECH_ERR_NOT_FOUND);
}

/** Rays with masks, the overlap with the level, and a body that a game moves. */
static void check_level(const Bench *b) {
    const MoTechPhysicsApi *api = b->api;
    MoTechBodyDesc desc = ball(MOTECH_MOTION_MOVED, motech_vec3(0, FAR_AWAY, 0), 1.0f);
    MoTechBodyId lift = 0;
    EXPECT_PHYSICS(b->report, api->body_create(b->world, &desc, &lift) == MOTECH_OK);
    MoTechRay ray = {{-RAY_START, FAR_AWAY, 0}, {1, 0, 0}, FAR_AWAY, 1};
    MoTechRayHit hit = {0};
    EXPECT_PHYSICS(b->report, api->raycast(b->world, &ray, &hit) == 1 && hit.body == lift);
    EXPECT_PHYSICS(b->report,
                   near(hit.distance, RAY_START - 1.0f, CLOSE) && near(hit.point.x, -1.0f, CLOSE));
    EXPECT_PHYSICS(b->report, near(hit.normal.x, -1.0f, CLOSE) && hit.ragdoll == 0);
    EXPECT_PHYSICS(b->report, hit.joint == -1 && hit.surface == 0);
    ray.max_distance = 2.0f;
    EXPECT_PHYSICS(b->report, api->raycast(b->world, &ray, &hit) == 0);
    ray.max_distance = FAR_AWAY;
    ray.mask = 2;
    EXPECT_PHYSICS(b->report, api->raycast(b->world, &ray, &hit) == 0);

    MoTechBodyDesc probe =
        ball(MOTECH_MOTION_FREE, motech_vec3(1.0f + QUARTER, FAR_AWAY, 0), RADIUS);
    MoTechOverlap over = {0};
    EXPECT_PHYSICS(b->report, api->overlap(b->world, &probe, &over) == 1 && over.body == lift);
    EXPECT_PHYSICS(b->report,
                   near(over.depth, RADIUS - QUARTER, CLOSE) && near(over.way_out.x, 1.0f, CLOSE));
    probe.position.x = 2.0f;
    EXPECT_PHYSICS(b->report, api->overlap(b->world, &probe, &over) == 0);

    MoTechPose up = {{0, FAR_AWAY + RADIUS, 0}, {0, 0, 0, 1}};
    EXPECT_PHYSICS(b->report, api->body_move(b->world, lift, &up) == MOTECH_OK);
    bench_run(b, 1);
    MoTechBodyState state = {0};
    EXPECT_PHYSICS(b->report, api->body_state(b->world, lift, &state) == MOTECH_OK);
    EXPECT_PHYSICS(b->report, near(state.position.y, up.position.y, CLOSE));
    bench_run(b, 1);
    EXPECT_PHYSICS(b->report, api->body_state(b->world, lift, &state) == MOTECH_OK);
    EXPECT_PHYSICS(b->report, near(state.position.y, up.position.y, CLOSE));
    EXPECT_PHYSICS(b->report, api->body_set_mask(b->world, lift, 0) == MOTECH_OK);
    EXPECT_PHYSICS(b->report, api->body_destroy(b->world, lift) == MOTECH_OK);
}

/** Three balls one above the other, on two joints that flex to one side. */
static void chain(const Bench *b, MoTechRagdollJoint joints[BONES], MoTechVec3 at,
                  const uint32_t anatomy[BONES], float flex) {
    static const char *const names[BONES] = {"hips", "spine", "head"};
    MoTechJointPlace place = {
        .bone = {0, 1, 0}, .along = {0, 1, 0}, .bend = {flex, 0, 0}, .out = {0, 0, 1}};
    for (size_t i = 0; i < BONES; i++) {
        const MoTechVec3 middle = motech_vec3(at.x, at.y + (float)i * BONE_GAP, at.z);
        joints[i] = (MoTechRagdollJoint){.bone = names[i],
                                         .parent = (int32_t)i - 1,
                                         .body = ball(MOTECH_MOTION_FREE, middle, BONE_RADIUS)};
        place.parent = place.child;
        place.child = (MoTechPose){middle, {0, 0, 0, 1}};
        place.pivot = motech_vec3(at.x, middle.y - BONE_GAP / 2, at.z);
        place.anatomy = anatomy[i];
        EXPECT_PHYSICS(b->report, i == 0 || motech_joint_bind(&place, &joints[i]) == MOTECH_OK);
    }
}

/** The chain as a back with a neck. */
static void back(const Bench *b, MoTechRagdollJoint joints[BONES], MoTechVec3 at) {
    static const uint32_t anatomy[BONES] = {0, MOTECH_ANATOMY_SPINE, MOTECH_ANATOMY_NECK};
    chain(b, joints, at, anatomy, -1.0f);
}

/** The chain as an arm, whose second joint is a hinge. */
static void arm(const Bench *b, MoTechRagdollJoint joints[BONES], MoTechVec3 at) {
    static const uint32_t anatomy[BONES] = {0, MOTECH_ANATOMY_SHOULDER, MOTECH_ANATOMY_ELBOW};
    chain(b, joints, at, anatomy, -1.0f);
}

/** A joint that bends the wrong way or too far is refused, whatever plugin runs it. */
static void check_anatomy(const Bench *b) {
    MoTechRagdollJoint joints[BONES];
    arm(b, joints, motech_vec3(FAR_AWAY, 0, 0));
    const MoTechRagdollJoint right = joints[2];
    const MoTechRagdollDesc desc = {joints, BONES};
    enum { AGAINST, REVERSED, BACKWARDS, TOO_FAR, NAMELESS, WRONGS };
    MoTechRagdollJoint wrong[WRONGS] = {right, right, right, right, right};
    wrong[AGAINST].bend = motech_vec3_scale(right.bend, -1.0f);
    wrong[REVERSED].parent_frame.rotation = /* half a turn around the bone */
        motech_quat_mul(right.parent_frame.rotation, (MoTechQuat){0, 1, 0, 0});
    wrong[BACKWARDS].bend_min = -right.bend_max;
    wrong[TOO_FAR].bend_max = 2.0f * right.bend_max;
    wrong[NAMELESS].anatomy = 0;
    MoTechRagdollId rag = 0;
    for (size_t i = 0; i < WRONGS; i++) {
        joints[2] = wrong[i];
        EXPECT_PHYSICS(b->report,
                       b->api->ragdoll_create(b->world, &desc, &rag) == MOTECH_ERR_INVALID);
    }
    joints[2] = right;
    EXPECT_PHYSICS(b->report, b->api->ragdoll_create(b->world, &desc, &rag) == MOTECH_OK);
    EXPECT_PHYSICS(b->report, b->api->ragdoll_destroy(b->world, rag) == MOTECH_OK);
}

/** Names, poses, hits and refusals of a ragdoll. */
static void check_ragdoll(const Bench *b) {
    const MoTechPhysicsApi *api = b->api;
    MoTechRagdollJoint joints[BONES];
    back(b, joints, motech_vec3(FAR_AWAY, 0, 0));
    MoTechRagdollDesc desc = {joints, BONES};
    MoTechRagdollId rag = 0;
    joints[1].body.velocity = motech_vec3(2.0f * MOTECH_RAGDOLL_ENTRY_SPEED, 0, 0);
    EXPECT_PHYSICS(b->report, api->ragdoll_create(b->world, &desc, &rag) == MOTECH_ERR_INVALID);
    joints[1].body.velocity = motech_vec3(0, 0, 0);
    joints[2].body.position.y = NAN;
    EXPECT_PHYSICS(b->report,
                   api->ragdoll_create(b->world, &desc, &rag) == MOTECH_ERR_INVALID && rag == 0);
    joints[2].body.position.y = 2.0f * BONE_GAP;
    EXPECT_PHYSICS(b->report, api->ragdoll_create(b->world, &desc, &rag) == MOTECH_OK && rag != 0);
    MoTechBodyId head = 0;
    EXPECT_PHYSICS(b->report, api->ragdoll_bone(b->world, rag, joints[2].bone, &head) == MOTECH_OK);
    EXPECT_PHYSICS(b->report,
                   api->ragdoll_bone(b->world, rag, "tail", &head) == MOTECH_ERR_NOT_FOUND);
    MoTechPose pose[BONES] = {0};
    EXPECT_PHYSICS(b->report, api->ragdoll_pose(b->world, rag, pose, 1) == MOTECH_ERR_INVALID);
    EXPECT_PHYSICS(b->report, api->ragdoll_pose(b->world, rag, pose, BONES) == MOTECH_OK);
    EXPECT_PHYSICS(b->report, near(pose[2].position.y, 2.0f * BONE_GAP, CLOSE));

    MoTechRay ray = {{FAR_AWAY - RAY_START, 2.0f * BONE_GAP, 0}, {PUSH, 0, 0}, FAR_AWAY, 1};
    MoTechRayHit hit = {0};
    EXPECT_PHYSICS(b->report, motech_physics_hit_impulse(api, b->world, &ray, PUSH, &hit) == 1);
    EXPECT_PHYSICS(b->report, hit.body == head && hit.ragdoll == rag && hit.joint == 2);
    MoTechBodyState state = {0};
    EXPECT_PHYSICS(b->report, api->body_state(b->world, head, &state) == MOTECH_OK);
    EXPECT_PHYSICS(b->report, near(state.velocity.x, PUSH / MASS, CLOSE));
    EXPECT_PHYSICS(b->report, api->body_destroy(b->world, head) != MOTECH_OK);
    EXPECT_PHYSICS(b->report, api->ragdoll_destroy(b->world, rag) == MOTECH_OK);
    EXPECT_PHYSICS(b->report, api->ragdoll_destroy(b->world, rag) == MOTECH_ERR_NOT_FOUND);
    EXPECT_PHYSICS(b->report, api->body_state(b->world, head, &state) == MOTECH_ERR_NOT_FOUND);
}

/** What one replay of the death gives: the ids it made and the hash at its end. */
typedef struct Replay {
    MoTechRagdollId ragdoll;
    MoTechBodyId crate;
    uint64_t hash;
} Replay;

/** True when the plugin under test offers ragdolls. */
static bool dolls(const Bench *b) {
    return (b->api->capabilities & MOTECH_PHYSICS_CAP_RAGDOLL) != 0;
}

/** Removes a body, lets a player die, adds a crate, and runs on. */
static Replay replay_death(const Bench *b, MoTechBodyId gone) {
    const MoTechPhysicsApi *api = b->api;
    Replay out = {0};
    EXPECT_PHYSICS(b->report, api->body_destroy(b->world, gone) == MOTECH_OK);
    if (dolls(b)) {
        MoTechRagdollJoint joints[BONES];
        back(b, joints, motech_vec3(0, 2.0f, 0));
        joints[0].body.velocity = motech_vec3(1.0f, 0, 2.0f);
        const MoTechRagdollDesc desc = {joints, BONES};
        EXPECT_PHYSICS(b->report, api->ragdoll_create(b->world, &desc, &out.ragdoll) == MOTECH_OK);
    }
    bench_run(b, 2);
    MoTechBodyDesc crate =
        ball(MOTECH_MOTION_FREE, motech_vec3(ASIDE, DROP_HEIGHT + 1.0f, 0), RADIUS);
    EXPECT_PHYSICS(b->report, api->body_create(b->world, &crate, &out.crate) == MOTECH_OK);
    bench_run(b, REPLAY_STEPS);
    EXPECT_PHYSICS(b->report, api->state_hash(b->world, &out.hash) == MOTECH_OK);
    return out;
}

/** Goes back to a tick before a death, plays it again, and jumps between both states. */
static void check_rollback(const Bench *b, uint8_t *before, uint8_t *after) {
    const MoTechPhysicsApi *api = b->api;
    MoTechBodyDesc desc = ball(MOTECH_MOTION_FIXED, motech_vec3(0, -1.0f, 0), 2.0f);
    MoTechBodyId ground = 0;
    MoTechBodyId gone = 0;
    EXPECT_PHYSICS(b->report, api->body_create(b->world, &desc, &ground) == MOTECH_OK);
    desc = ball(MOTECH_MOTION_FREE, motech_vec3(2.0f * ASIDE, DROP_HEIGHT, 0), RADIUS);
    EXPECT_PHYSICS(b->report, api->body_create(b->world, &desc, &gone) == MOTECH_OK);
    bench_run(b, FLIGHT_STEPS);

    size_t size = 0;
    EXPECT_PHYSICS(b->report, api->state_save(b->world, before, 1, &size) == MOTECH_ERR_FULL);
    EXPECT_PHYSICS(b->report, api->state_save(b->world, before, STATE_BYTES, &size) == MOTECH_OK);
    EXPECT_PHYSICS(b->report, size > 0 && size <= STATE_BYTES);
    uint64_t start = 0;
    EXPECT_PHYSICS(b->report, api->state_hash(b->world, &start) == MOTECH_OK);
    Replay first = replay_death(b, gone);
    EXPECT_PHYSICS(b->report, first.hash != start);
    size_t late = 0;
    EXPECT_PHYSICS(b->report, api->state_save(b->world, after, STATE_BYTES, &late) == MOTECH_OK);
    bench_run(b, REPLAY_STEPS);
    uint64_t end = 0;
    EXPECT_PHYSICS(b->report, api->state_hash(b->world, &end) == MOTECH_OK);

    /* the dead player lives again and the removed body is back */
    const size_t cut = size > 0 ? size - 1 : 0; /* a failed save left no size */
    EXPECT_PHYSICS(b->report, api->state_restore(b->world, before, cut) != MOTECH_OK);
    EXPECT_PHYSICS(b->report, api->state_restore(b->world, before, size) == MOTECH_OK);
    uint64_t hash = 0;
    EXPECT_PHYSICS(b->report, api->state_hash(b->world, &hash) == MOTECH_OK && hash == start);
    MoTechPose pose[BONES] = {0};
    EXPECT_PHYSICS(b->report, !dolls(b) || api->ragdoll_pose(b->world, first.ragdoll, pose,
                                                             BONES) == MOTECH_ERR_NOT_FOUND);
    MoTechBodyState state = {0};
    EXPECT_PHYSICS(b->report, api->body_state(b->world, gone, &state) == MOTECH_OK);
    Replay second = replay_death(b, gone);
    EXPECT_PHYSICS(b->report, second.ragdoll == first.ragdoll && second.crate == first.crate);
    EXPECT_PHYSICS(b->report, second.hash == first.hash);

    /* a jump forward brings back the dead body, and the match goes on as before */
    EXPECT_PHYSICS(b->report, api->state_restore(b->world, before, size) == MOTECH_OK);
    EXPECT_PHYSICS(b->report, api->state_restore(b->world, after, late) == MOTECH_OK);
    EXPECT_PHYSICS(b->report, !dolls(b) || api->ragdoll_pose(b->world, first.ragdoll, pose,
                                                             BONES) == MOTECH_OK);
    bench_run(b, REPLAY_STEPS);
    EXPECT_PHYSICS(b->report, api->state_hash(b->world, &hash) == MOTECH_OK && hash == end);
}

/** Changes the mass of a ball, and a restore brings the old mass back. */
static void check_matter(const Bench *b, uint8_t *before) {
    const MoTechPhysicsApi *api = b->api;
    const MoTechBodyDesc desc = ball(MOTECH_MOTION_FREE, motech_vec3(0, FAR_AWAY, 0), RADIUS);
    MoTechBodyId id = 0;
    EXPECT_PHYSICS(b->report, api->body_create(b->world, &desc, &id) == MOTECH_OK);
    size_t size = 0;
    uint64_t start = 0;
    uint64_t hash = 0;
    EXPECT_PHYSICS(b->report, api->state_save(b->world, before, STATE_BYTES, &size) == MOTECH_OK);
    EXPECT_PHYSICS(b->report, api->state_hash(b->world, &start) == MOTECH_OK);
    MoTechBodyMatter matter = {.mass = 0.0f, .friction = 1.0f, .bounce = 1.0f};
    EXPECT_PHYSICS(b->report, api->body_set_matter(b->world, id, &matter) == MOTECH_ERR_INVALID);
    matter.mass = 2.0f * MASS;
    EXPECT_PHYSICS(b->report, api->body_set_matter(b->world, 0, &matter) == MOTECH_ERR_NOT_FOUND);
    EXPECT_PHYSICS(b->report, api->body_set_matter(b->world, id, &matter) == MOTECH_OK);
    EXPECT_PHYSICS(b->report, api->state_hash(b->world, &hash) == MOTECH_OK && hash != start);
    const MoTechVec3 push = motech_vec3(PUSH, 0, 0);
    MoTechBodyState state = {0};
    EXPECT_PHYSICS(b->report, api->body_impulse(b->world, id, push, nullptr) == MOTECH_OK);
    EXPECT_PHYSICS(b->report, api->body_state(b->world, id, &state) == MOTECH_OK);
    EXPECT_PHYSICS(b->report, near(state.velocity.x, PUSH / matter.mass, CLOSE));
    EXPECT_PHYSICS(b->report, api->state_restore(b->world, before, size) == MOTECH_OK);
    EXPECT_PHYSICS(b->report, api->state_hash(b->world, &hash) == MOTECH_OK && hash == start);
    EXPECT_PHYSICS(b->report, api->body_impulse(b->world, id, push, nullptr) == MOTECH_OK);
    EXPECT_PHYSICS(b->report, api->body_state(b->world, id, &state) == MOTECH_OK);
    EXPECT_PHYSICS(b->report, near(state.velocity.x, PUSH / MASS, CLOSE));
}

/** Drops a ball on a floor of two triangles and reads the surface back. */
static void check_mesh(const Bench *b) {
    const MoTechPhysicsApi *api = b->api;
    static const MoTechVec3 corners[] = {{-FLOOR_HALF, 0, -FLOOR_HALF},
                                         {FLOOR_HALF, 0, -FLOOR_HALF},
                                         {FLOOR_HALF, 0, FLOOR_HALF},
                                         {-FLOOR_HALF, 0, FLOOR_HALF}};
    static const uint32_t indices[] = {0, 2, 1, 0, 3, 2};
    static const uint32_t outside[] = {0, 2, 1, 0, 9, 2};
    static const uint16_t surfaces[] = {SURFACE, SURFACE};
    MoTechLevelMesh mesh = {corners, outside, surfaces, CORNERS, 2};
    MoTechMeshId id = 0;
    EXPECT_PHYSICS(b->report, api->mesh_create(b->world, &mesh, &id) == MOTECH_ERR_INVALID);
    mesh.indices = indices;
    static const MoTechVec3 broken[] = {{-FLOOR_HALF, 0, -FLOOR_HALF},
                                        {FLOOR_HALF, NAN, -FLOOR_HALF},
                                        {FLOOR_HALF, 0, FLOOR_HALF},
                                        {-FLOOR_HALF, 0, FLOOR_HALF}};
    mesh.vertices = broken;
    EXPECT_PHYSICS(b->report, api->mesh_create(b->world, &mesh, &id) == MOTECH_ERR_INVALID);
    mesh.vertices = corners;
    EXPECT_PHYSICS(b->report, api->mesh_create(b->world, &mesh, &id) == MOTECH_OK && id != 0);
    MoTechBodyDesc desc = ball(MOTECH_MOTION_FIXED, motech_vec3(0, 0, 0), 0.0f);
    desc.shape = MOTECH_SHAPE_MESH;
    desc.mesh = id;
    MoTechBodyId level = 0;
    EXPECT_PHYSICS(b->report, api->body_create(b->world, &desc, &level) == MOTECH_OK);
    desc = ball(MOTECH_MOTION_FREE, motech_vec3(QUARTER, 2.0f, 2.0f * QUARTER), RADIUS);
    desc.friction = RADIUS;
    MoTechBodyId fell = 0;
    EXPECT_PHYSICS(b->report, api->body_create(b->world, &desc, &fell) == MOTECH_OK);
    bench_run(b, FALL_STEPS);
    MoTechBodyState state = {0};
    EXPECT_PHYSICS(b->report, api->body_state(b->world, fell, &state) == MOTECH_OK);
    EXPECT_PHYSICS(b->report, near(state.position.y, RADIUS, SOFT) && state.resting == 1);

    MoTechRay ray = {{RAY_START, RAY_START, -RAY_START}, {0, -1, 0}, FAR_AWAY, 1};
    MoTechRayHit hit = {0};
    EXPECT_PHYSICS(b->report, api->raycast(b->world, &ray, &hit) == 1 && hit.body == level);
    EXPECT_PHYSICS(b->report, hit.surface == SURFACE && near(hit.normal.y, 1.0f, CLOSE));
    EXPECT_PHYSICS(b->report, api->mesh_destroy(b->world, id) == MOTECH_ERR_READONLY);
    EXPECT_PHYSICS(b->report, api->body_destroy(b->world, level) == MOTECH_OK);
    EXPECT_PHYSICS(b->report, api->mesh_destroy(b->world, id) == MOTECH_OK);
}

/** Pulls the joints of a floating ragdoll to a pose and measures how close they get. */
static void check_drive(const Bench *b) {
    const MoTechPhysicsApi *api = b->api;
    MoTechRagdollJoint joints[BONES];
    back(b, joints, motech_vec3(0, 0, 0));
    MoTechRagdollDesc desc = {joints, BONES};
    MoTechRagdollId rag = 0;
    EXPECT_PHYSICS(b->report, api->ragdoll_create(b->world, &desc, &rag) == MOTECH_OK);
    MoTechQuat want = {0, 0, DRIVE_SIN, DRIVE_COS};
    MoTechQuat targets[BONES] = {{0, 0, 0, 1}, want, want};
    float strengths[BONES] = {1, 1, 1};
    MoTechRagdollDrive drive = {targets, strengths, BONES, 0.0f, 1.0f, DRIVE_TORQUE};
    EXPECT_PHYSICS(b->report, api->ragdoll_drive(b->world, rag, &drive) == MOTECH_ERR_INVALID);
    drive.hertz = DRIVE_HERTZ;
    strengths[1] = NAN;
    EXPECT_PHYSICS(b->report, api->ragdoll_drive(b->world, rag, &drive) == MOTECH_ERR_INVALID);
    strengths[1] = 1.0f;
    EXPECT_PHYSICS(b->report, api->ragdoll_drive(b->world, rag, &drive) == MOTECH_OK);
    bench_run(b, DRIVE_STEPS);
    MoTechPose pose[BONES] = {0};
    EXPECT_PHYSICS(b->report, api->ragdoll_pose(b->world, rag, pose, BONES) == MOTECH_OK);
    for (size_t i = 1; i < BONES; i++) {
        MoTechQuat turn =
            motech_quat_mul(motech_quat_inverse(pose[i - 1].rotation), pose[i].rotation);
        EXPECT_PHYSICS(b->report, fabsf(motech_quat_dot(turn, want)) >= DRIVE_CLOSE);
    }
}

/** The chain bent into a hook, its two ends on their way to each other. */
static void hook(const Bench *b, MoTechRagdollJoint joints[BONES], MoTechVec3 at) {
    /* the ends meet before two shoulders stop them */
    static const uint32_t anatomy[BONES] = {0, MOTECH_ANATOMY_SHOULDER, MOTECH_ANATOMY_SHOULDER};
    chain(b, joints, at, anatomy, 1.0f);
    const float reach = BONE_GAP / 2;
    for (size_t i = 0; i < BONES; i += 2) {
        const float side = i == 0 ? -1.0f : 1.0f; /* the hips hang under the spine */
        joints[i].body.position = motech_vec3(
            at.x + reach * FOLD_SIN, at.y + BONE_GAP + side * reach * (1.0f + FOLD_COS), at.z);
        joints[i].body.rotation = (MoTechQuat){0, 0, -side * FOLD_HALF_SIN, FOLD_HALF_COS};
        joints[i].body.velocity = motech_vec3(0, -side, 0);
    }
}

/** Lets a hook close and tells how near the middles of its ends came. */
static float nearest_ends(const Bench *b, MoTechVec3 at, const uint64_t *touches) {
    const MoTechPhysicsApi *api = b->api;
    MoTechRagdollJoint joints[BONES];
    hook(b, joints, at);
    MoTechRagdollDesc desc = {joints, BONES};
    MoTechRagdollId rag = 0;
    EXPECT_PHYSICS(b->report, api->ragdoll_create(b->world, &desc, &rag) == MOTECH_OK);
    if (touches != nullptr) {
        EXPECT_PHYSICS(b->report,
                       api->ragdoll_contacts(b->world, rag, touches, BONES) == MOTECH_OK);
    }
    float nearest = INFINITY;
    for (int i = 0; i < FOLD_STEPS; i++) {
        bench_run(b, 1);
        MoTechPose pose[BONES] = {0};
        EXPECT_PHYSICS(b->report, api->ragdoll_pose(b->world, rag, pose, BONES) == MOTECH_OK);
        const MoTechVec3 way = motech_vec3_sub(pose[2].position, pose[0].position);
        nearest = fminf(nearest, motech_vec3_length(way));
    }
    EXPECT_PHYSICS(b->report, api->ragdoll_destroy(b->world, rag) == MOTECH_OK);
    return nearest;
}

/** The ends of a chain pass through each other until they are named, and then they stop. */
static void check_own_contacts(const Bench *b) {
    const MoTechPhysicsApi *api = b->api;
    static const uint64_t ends[BONES] = {0, 0, 1};
    static const uint64_t none[BONES] = {0};
    constexpr float touching = 2.0f * BONE_RADIUS;
    const MoTechVec3 at = motech_vec3(0, 0, 0);
    EXPECT_PHYSICS(b->report, nearest_ends(b, at, nullptr) < touching - SOFT);
    EXPECT_PHYSICS(b->report, nearest_ends(b, at, none) < touching - SOFT);
    EXPECT_PHYSICS(b->report, nearest_ends(b, at, ends) > touching - SOFT);

    MoTechRagdollJoint joints[BONES];
    back(b, joints, at);
    MoTechRagdollDesc desc = {joints, BONES};
    MoTechRagdollId rag = 0;
    EXPECT_PHYSICS(b->report, api->ragdoll_create(b->world, &desc, &rag) == MOTECH_OK);
    static const uint64_t parent[BONES] = {0, 1, 0};
    static const uint64_t itself[BONES] = {0, 0, 4};
    static const uint64_t higher[BONES] = {2, 0, 0};
    EXPECT_PHYSICS(b->report,
                   api->ragdoll_contacts(b->world, rag, parent, BONES) == MOTECH_ERR_INVALID);
    EXPECT_PHYSICS(b->report,
                   api->ragdoll_contacts(b->world, rag, itself, BONES) == MOTECH_ERR_INVALID);
    EXPECT_PHYSICS(b->report,
                   api->ragdoll_contacts(b->world, rag, higher, BONES) == MOTECH_ERR_INVALID);
    EXPECT_PHYSICS(b->report,
                   api->ragdoll_contacts(b->world, rag, ends, BONES - 1) == MOTECH_ERR_INVALID);
    EXPECT_PHYSICS(b->report,
                   api->ragdoll_contacts(b->world, rag, nullptr, BONES) == MOTECH_ERR_INVALID);
    EXPECT_PHYSICS(b->report,
                   api->ragdoll_contacts(b->world, 0, ends, BONES) == MOTECH_ERR_NOT_FOUND);
    EXPECT_PHYSICS(b->report, api->ragdoll_destroy(b->world, rag) == MOTECH_OK);
}

/** Runs one part of the check in a world of its own. */
static void in_world(Bench *b, float gravity, void (*part)(const Bench *b)) {
    if (bench_open(b, gravity)) {
        part(b);
        b->api->world_destroy(b->world);
        b->world = nullptr;
    }
}

int motech_conformance_physics(MoTechConformance *r, const MoTechPhysicsApi *api) {
    if (!r) {
        return MOTECH_ERR_INVALID;
    }
    int rc = motech_physics_api_check(api);
    EXPECT_PHYSICS(r, rc == MOTECH_OK);
    if (rc != MOTECH_OK) {
        return motech_toy_verdict(r);
    }
    Bench b = {.report = r, .api = api, .rate = SLOW_RATE};
    in_world(&b, 0.0f, check_rate);
    b.rate = UNEVEN_RATE;
    in_world(&b, 0.0f, check_rate);
    b.rate = RATE;
    in_world(&b, 0.0f, check_refusals);
    in_world(&b, 0.0f, check_bad_numbers);
    in_world(&b, 0.0f, check_bad_motion);
    in_world(&b, 0.0f, check_flight);
    in_world(&b, GRAVITY, check_sleep);
    in_world(&b, 0.0f, check_level);
    if ((api->capabilities & MOTECH_PHYSICS_CAP_RAGDOLL) != 0) {
        in_world(&b, 0.0f, check_ragdoll);
        in_world(&b, 0.0f, check_anatomy);
    }
    if ((api->capabilities & MOTECH_PHYSICS_CAP_LEVEL_MESH) != 0) {
        in_world(&b, GRAVITY, check_mesh);
    }
    if ((api->capabilities & MOTECH_PHYSICS_CAP_POSE_DRIVE) != 0) {
        in_world(&b, 0.0f, check_drive);
    }
    if ((api->capabilities & MOTECH_PHYSICS_CAP_OWN_CONTACTS) != 0) {
        in_world(&b, 0.0f, check_own_contacts);
    }
    motech_conformance_bodies(r, api);
    if ((api->capabilities & MOTECH_PHYSICS_CAP_SAVE_STATE) != 0) {
        uint8_t *states = malloc(2 * STATE_BYTES);
        EXPECT_PHYSICS(r, states != nullptr);
        if (states && bench_open(&b, GRAVITY)) {
            check_rollback(&b, states, states + STATE_BYTES);
            api->world_destroy(b.world);
        }
        if (states && bench_open(&b, 0.0f)) {
            check_matter(&b, states);
            api->world_destroy(b.world);
        }
        free(states);
    }
    return motech_toy_verdict(r);
}
