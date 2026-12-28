#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#include "motech/ragdoll_anatomy.h"
#include "motech_jolt.h"

/*
 * A whole person hangs in the air and every joint of it is hit as hard as a world allows, tick
 * after tick, in each of 26 directions. No knee or elbow goes past straight, and no shoulder, hip,
 * spine or neck leaves its range. The program stays within 100 ms of processor time.
 */

constexpr int BUDGET_MS = 100;
constexpr uint64_t RATE = 60;
constexpr float KICK = 15.0f; /* the most speed that one push may add, in metres a second */
constexpr int PUSHED_TICKS = 4;
constexpr int REST_TICKS = 6;
constexpr float DEGREE = 0.01745329252f;
/* How far a joint may give for a moment while it is hit, and once nothing pushes it, in degrees. */
constexpr float GIVE = 10.0f;
constexpr float SETTLED = 10.0f;

enum {
    HIPS,
    SPINE,
    HEAD,
    ARM_L,
    FOREARM_L,
    HAND_L,
    ARM_R,
    FOREARM_R,
    HAND_R,
    THIGH_L,
    SHIN_L,
    FOOT_L,
    THIGH_R,
    SHIN_R,
    FOOT_R,
    BONES
};

/* A bone from its joint to its end. */
typedef struct Bone {
    const char *name;
    int32_t parent;
    uint32_t anatomy;
    MoTechVec3 from;
    MoTechVec3 to;
    float mass;
} Bone;

/* A person of 73 kg who stands with hanging arms, its left at +x, and faces +z. */
static const Bone PERSON[BONES] = {
    {"hips", -1, 0, {0, 0.95f, 0}, {0, 1.12f, 0}, 12},
    {"spine", HIPS, MOTECH_ANATOMY_SPINE, {0, 1.12f, 0}, {0, 1.5f, 0}, 22},
    {"head", SPINE, MOTECH_ANATOMY_NECK, {0, 1.52f, 0}, {0, 1.75f, 0}, 5},
    {"arm_l", SPINE, MOTECH_ANATOMY_SHOULDER, {0.2f, 1.45f, 0}, {0.2f, 1.17f, 0}, 3},
    {"forearm_l", ARM_L, MOTECH_ANATOMY_ELBOW, {0.2f, 1.17f, 0}, {0.2f, 0.92f, 0}, 2},
    {"hand_l", FOREARM_L, MOTECH_ANATOMY_WRIST, {0.2f, 0.92f, 0}, {0.2f, 0.76f, 0}, 1},
    {"arm_r", SPINE, MOTECH_ANATOMY_SHOULDER, {-0.2f, 1.45f, 0}, {-0.2f, 1.17f, 0}, 3},
    {"forearm_r", ARM_R, MOTECH_ANATOMY_ELBOW, {-0.2f, 1.17f, 0}, {-0.2f, 0.92f, 0}, 2},
    {"hand_r", FOREARM_R, MOTECH_ANATOMY_WRIST, {-0.2f, 0.92f, 0}, {-0.2f, 0.76f, 0}, 1},
    {"thigh_l", HIPS, MOTECH_ANATOMY_HIP, {0.1f, 0.92f, 0}, {0.1f, 0.5f, 0}, 7},
    {"shin_l", THIGH_L, MOTECH_ANATOMY_KNEE, {0.1f, 0.5f, 0}, {0.1f, 0.1f, 0}, 4},
    {"foot_l", SHIN_L, MOTECH_ANATOMY_ANKLE, {0.1f, 0.1f, 0}, {0.1f, 0.05f, 0.2f}, 1},
    {"thigh_r", HIPS, MOTECH_ANATOMY_HIP, {-0.1f, 0.92f, 0}, {-0.1f, 0.5f, 0}, 7},
    {"shin_r", THIGH_R, MOTECH_ANATOMY_KNEE, {-0.1f, 0.5f, 0}, {-0.1f, 0.1f, 0}, 4},
    {"foot_r", SHIN_R, MOTECH_ANATOMY_ANKLE, {-0.1f, 0.1f, 0}, {-0.1f, 0.05f, 0.2f}, 1},
};

static int g_failures;

#define CHECK(cond)                                                                                \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            (void)fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond);         \
            g_failures++;                                                                          \
        }                                                                                          \
    } while (0)

/* The direction of a bone from its joint to its end. */
static MoTechVec3 way_of(const Bone *bone) {
    return motech_vec3_normalize(motech_vec3_sub(bone->to, bone->from));
}

/* The turn that takes the y axis, along which a capsule lies, to a direction. */
static MoTechQuat upright(MoTechVec3 y) {
    if (y.y < -0.999f) {
        return motech_quat(1, 0, 0, 0);
    }
    const MoTechVec3 axis = motech_vec3_cross(motech_vec3(0, 1, 0), y);
    return motech_quat_normalize(motech_quat(axis.x, axis.y, axis.z, 1.0f + y.y));
}

/* Lays out the person and binds every joint by its anatomy. */
static void make_person(MoTechRagdollJoint joints[BONES]) {
    for (size_t i = 0; i < BONES; i++) {
        const Bone *bone = &PERSON[i];
        const float length = motech_vec3_length(motech_vec3_sub(bone->to, bone->from));
        const float radius = 0.04f;
        joints[i] = (MoTechRagdollJoint){
            .bone = bone->name,
            .parent = bone->parent,
            .body = {.shape = MOTECH_SHAPE_CAPSULE,
                     .motion = MOTECH_MOTION_FREE,
                     .size = {radius, fmaxf(length / 2 - radius, 0.02f), 0},
                     .position = motech_vec3_scale(motech_vec3_add(bone->from, bone->to), 0.5f),
                     .rotation = upright(way_of(bone)),
                     .mass = bone->mass,
                     .group = 1,
                     .mask = 1},
        };
        if (bone->parent < 0) {
            continue;
        }
        const MoTechBodyDesc *upper = &joints[bone->parent].body;
        const MoTechTrunk trunk = {{bone->from.x < 0 ? -1.0f : 1.0f, 0, 0}, {0, 1, 0}, {0, 0, 1}};
        MoTechJointPlace place = {.anatomy = bone->anatomy,
                                  .parent = {upper->position, upper->rotation},
                                  .child = {joints[i].body.position, joints[i].body.rotation},
                                  .pivot = bone->from,
                                  .bone = way_of(bone)};
        CHECK(motech_joint_stance(&trunk, way_of(&PERSON[bone->parent]), &place) == MOTECH_OK);
        CHECK(motech_joint_bind(&place, &joints[i]) == MOTECH_OK);
    }
}

/* How far a joint is past its range, in degrees, and below 0 within it. */
static float past_range(const MoTechRagdollJoint *joint, const MoTechPose *upper,
                        const MoTechPose *lower) {
    const bool hinge = joint->kind == MOTECH_JOINT_HINGE;
    const MoTechQuat frame = motech_quat_mul(upper->rotation, joint->parent_frame.rotation);
    const MoTechQuat bone = motech_quat_mul(lower->rotation, joint->child_frame.rotation);
    const MoTechVec3 along = hinge ? motech_vec3(0, 1, 0) : motech_vec3(1, 0, 0);
    /* the bone as the joint sees it while the limb is straight */
    const MoTechVec3 way =
        motech_quat_rotate(motech_quat_inverse(frame), motech_quat_rotate(bone, along));
    if (hinge) {
        const float angle = atan2f(way.z, way.y);
        const float off_plane = asinf(fminf(fabsf(way.x), 1.0f));
        const float past = fmaxf(joint->bend_min - angle, angle - joint->bend_max);
        return fmaxf(past, off_plane) / DEGREE;
    }
    /* the reach to the back and to each side, where the range ends short of a right angle */
    const float back = asinf(fminf(-way.y, 1.0f)) + joint->bend_min;
    float past = back;
    if (joint->bend_max < 90 * DEGREE) {
        past = fmaxf(past, asinf(fminf(way.y, 1.0f)) - joint->bend_max);
    }
    if (joint->side_max < 90 * DEGREE) {
        past = fmaxf(past, asinf(fminf(way.z, 1.0f)) - joint->side_max);
    }
    if (joint->side_min > -90 * DEGREE) {
        past = fmaxf(past, asinf(fminf(-way.z, 1.0f)) + joint->side_min);
    }
    return past / DEGREE;
}

/* The worst joint of a person now, in degrees past its range. */
static float worst_of(const MoTechPhysicsApi *api, MoTechPhysicsWorld *world, MoTechRagdollId doll,
                      const MoTechRagdollJoint joints[BONES], float most[BONES]) {
    MoTechPose pose[BONES];
    CHECK(api->ragdoll_pose(world, doll, pose, BONES) == MOTECH_OK);
    float worst = -INFINITY;
    for (size_t i = 1; i < BONES; i++) {
        const float past = past_range(&joints[i], &pose[joints[i].parent], &pose[i]);
        CHECK(isfinite(past));
        most[i] = fmaxf(most[i], past);
        worst = fmaxf(worst, past);
    }
    return worst;
}

/* Hits one bone at its end, tick after tick, and holds its parent back by the same push. */
static void shove(const MoTechPhysicsApi *api, MoTechPhysicsWorld *world, MoTechRagdollId doll,
                  size_t bone, MoTechVec3 way) {
    MoTechPose pose[BONES];
    CHECK(api->ragdoll_pose(world, doll, pose, BONES) == MOTECH_OK);
    const MoTechVec3 half =
        motech_vec3_scale(motech_vec3_sub(PERSON[bone].to, PERSON[bone].from), 0.5f);
    const MoTechVec3 end = motech_quat_rotate(
        motech_quat_mul(pose[bone].rotation, motech_quat_inverse(upright(way_of(&PERSON[bone])))),
        half);
    const MoTechVec3 tip = motech_vec3_add(pose[bone].position, end);
    MoTechBodyId lower = 0;
    MoTechBodyId upper = 0;
    CHECK(api->ragdoll_bone(world, doll, PERSON[bone].name, &lower) == MOTECH_OK);
    CHECK(api->ragdoll_bone(world, doll, PERSON[PERSON[bone].parent].name, &upper) == MOTECH_OK);
    const MoTechVec3 push = motech_vec3_scale(way, KICK * PERSON[bone].mass);
    CHECK(api->body_impulse(world, lower, push, &tip) == MOTECH_OK);
    CHECK(api->body_impulse(world, upper, motech_vec3_scale(push, -1.0f), nullptr) == MOTECH_OK);
}

/* Every other joint takes every direction, from the first or the second on. */
static void test_no_joint_bends_wrong(const MoTechPhysicsApi *api, size_t first) {
    const MoTechPhysicsConfig config = {.table = MOTECH_TABLE_HEADER(MoTechPhysicsConfig),
                                        .tick_rate = {RATE, MOTECH_NS_PER_SECOND},
                                        .max_bodies = BONES,
                                        .max_ragdolls = 1,
                                        .threads = 1,
                                        .max_speed = 32,
                                        .max_spin = 20,
                                        .max_kick = KICK,
                                        .rest_speed = 0.05f,
                                        .rest_seconds = 0.5f,
                                        .state_bytes = 65536,
                                        .collision_steps = 1};
    MoTechPhysicsWorld *world = nullptr;
    CHECK(api->world_create(api->self, &config, &world) == MOTECH_OK);
    if (!world) {
        exit(1);
    }
    MoTechRagdollJoint joints[BONES];
    make_person(joints);
    const MoTechRagdollDesc desc = {joints, BONES};
    float hit[BONES];
    float rest[BONES];
    for (size_t i = 0; i < BONES; i++) {
        hit[i] = rest[i] = -INFINITY;
    }
    for (size_t bone = first; bone < BONES; bone += 2) {
        for (int d = 0; d < 27; d++) {
            const MoTechVec3 raw =
                motech_vec3((float)(d % 3 - 1), (float)(d / 3 % 3 - 1), (float)(d / 9 - 1));
            if (motech_vec3_length(raw) == 0.0f) {
                continue;
            }
            const MoTechVec3 way = motech_vec3_normalize(raw);
            MoTechRagdollId doll = 0;
            CHECK(api->ragdoll_create(world, &desc, &doll) == MOTECH_OK);
            for (int tick = 0; tick < PUSHED_TICKS; tick++) {
                shove(api, world, doll, bone, way);
                CHECK(api->step(world) == MOTECH_OK);
                (void)worst_of(api, world, doll, joints, hit);
            }
            for (int tick = 0; tick < REST_TICKS; tick++) {
                CHECK(api->step(world) == MOTECH_OK);
            }
            (void)worst_of(api, world, doll, joints, rest);
            CHECK(api->ragdoll_destroy(world, doll) == MOTECH_OK);
        }
    }
    for (size_t i = 1; i < BONES; i++) {
        (void)printf("%-10s %6.2f degrees past its range while hit, %6.2f after\n", PERSON[i].name,
                     (double)hit[i], (double)rest[i]);
        CHECK(hit[i] <= GIVE);
        CHECK(rest[i] <= SETTLED);
    }
    api->world_destroy(world);
}

/* The one argument is 1 or 2, the joint to begin with. Each half is a test of its own. */
int main(int argc, char **argv) {
    if (argc != 2 || (argv[1][0] != '1' && argv[1][0] != '2')) {
        return 2;
    }
    MoTechJolt *plugin = nullptr;
    CHECK(motech_jolt_create(&plugin) == MOTECH_OK);
    if (!plugin) {
        return 1;
    }
    const clock_t before = clock();
    test_no_joint_bends_wrong(motech_jolt_api(plugin), argv[1][0] == '1' ? 1 : 2);
    const double used = (double)(clock() - before) * 1000 / CLOCKS_PER_SEC;
    motech_jolt_destroy(plugin);
    (void)printf("joint limits: %.0f ms of processor time\n", used);
#ifdef MOTECH_JOLT_TIMED
    CHECK(used <= BUDGET_MS);
#endif
    return g_failures == 0 ? 0 : 1;
}
