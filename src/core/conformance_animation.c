#include "motech/conformance.h"

#include <math.h>
#include <string.h>

#include "conformance_toy.h"

/**
 * @module Checks an Animation plugin table on a small skeleton: samples, blends, model matrices and
 * both solvers. A sample MUST NOT depend on the samples before it.
 */

/** The joints: a leg of three below the root, and an arm that is listed after it. */
enum Joint : uint32_t { ROOT, THIGH, SHIN, FOOT, ARM, JOINTS };
constexpr size_t WRONG_COUNT = 4;
constexpr float LENGTH = 2.0f;
constexpr float CLOSE = 2.0e-3f;
constexpr float NEAR_TARGET = 0.01f;
constexpr float QUARTER_SIN = 0.70710678f; /* half the angle of a quarter turn */
constexpr float EIGHTH_SIN = 0.38268343f;
constexpr float EIGHTH_COS = 0.92387953f;
constexpr float BONE = 0.5f;
constexpr float WAY = 4.0f;
constexpr uint32_t UNKNOWN = 4095;
constexpr uint32_t AXIS_Z_X = 8; /* the x part of the z axis in a column major matrix */
constexpr uint32_t PLACE_X = 12;

#define EXPECT_ANIMATION(r, cond) motech_toy_expect((r), (cond), #cond, __LINE__)

/** The names of the joints. */
static const char *const NAMES[JOINTS] = {"root", "thigh", "shin", "foot", "arm"};

/** One plugin under test with a skeleton and a clip. */
typedef struct Stage {
    MoTechConformance *report;
    const MoTechAnimationApi *api;
    MoTechSkeletonId skeleton;
    MoTechClipId clip;
    MoTechTransform rest[JOINTS];
} Stage;

/** True when two numbers are close. */
static bool near(float a, float b) {
    return fabsf(a - b) <= CLOSE;
}

/** True when two rotations are close, on either side of the sphere. */
static bool same_turn(MoTechQuat a, MoTechQuat b) {
    return fabsf(motech_quat_dot(a, b)) >= 1.0f - CLOSE;
}

/** Creates the skeleton: the root stands two bones high and the leg hangs down to the ground. */
static void make_skeleton(Stage *s) {
    static const int32_t parents[JOINTS] = {-1, 0, 1, 2, 0};
    static const MoTechVec3 places[JOINTS] = {
        {0, 2 * BONE, 0}, {0, 0, 0}, {0, -BONE, 0}, {0, -BONE, 0}, {BONE, BONE, 0}};
    MoTechSkeletonJoint joints[JOINTS];
    for (size_t i = 0; i < JOINTS; i++) {
        s->rest[i] = (MoTechTransform){places[i], {0, 0, 0, 1}, {1, 1, 1}};
        joints[i] = (MoTechSkeletonJoint){NAMES[i], parents[i], s->rest[i]};
    }
    MoTechSkeletonDesc desc = {joints, JOINTS};
    const MoTechAnimationApi *api = s->api;
    EXPECT_ANIMATION(s->report, api->skeleton_create(api->self, &desc, &s->skeleton) == MOTECH_OK);
    EXPECT_ANIMATION(s->report, s->skeleton != 0);
    joints[1].parent = 2;
    MoTechSkeletonId none = 0;
    EXPECT_ANIMATION(s->report,
                     api->skeleton_create(api->self, &desc, &none) == MOTECH_ERR_INVALID && !none);
}

/** Creates the clip: the root walks along x and the arm turns by a quarter around y. */
static void make_clip(Stage *s) {
    static const MoTechVec3Key walk[] = {{0, {0, 2 * BONE, 0}}, {LENGTH, {WAY, 2 * BONE, 0}}};
    static const MoTechQuatKey turn[] = {{0, {0, 0, 0, 1}},
                                         {LENGTH, {0, QUARTER_SIN, 0, QUARTER_SIN}}};
    MoTechClipTrack tracks[JOINTS] = {0};
    tracks[0].positions = walk;
    tracks[0].position_count = 2;
    tracks[ARM].rotations = turn;
    tracks[ARM].rotation_count = 2;
    MoTechClipDesc desc = {s->skeleton, LENGTH, tracks, JOINTS};
    const MoTechAnimationApi *api = s->api;
    EXPECT_ANIMATION(s->report, api->clip_create(api->self, &desc, &s->clip) == MOTECH_OK);
    EXPECT_ANIMATION(s->report, s->clip != 0);
    MoTechClipId none = 0;
    desc.skeleton = UNKNOWN;
    EXPECT_ANIMATION(s->report,
                     api->clip_create(api->self, &desc, &none) == MOTECH_ERR_NOT_FOUND && !none);
    desc.skeleton = s->skeleton;
    desc.seconds = 1.0f; /* the last keys lie past the end */
    EXPECT_ANIMATION(s->report,
                     api->clip_create(api->self, &desc, &none) == MOTECH_ERR_INVALID && !none);
}

/** True when two poses hold the same bits. */
static bool same_bits(const MoTechTransform a[JOINTS], const MoTechTransform b[JOINTS]) {
    uint32_t left[JOINTS * sizeof(MoTechTransform) / sizeof(uint32_t)];
    uint32_t right[JOINTS * sizeof(MoTechTransform) / sizeof(uint32_t)];
    memcpy(left, a, sizeof(left));
    memcpy(right, b, sizeof(right));
    return memcmp(left, right, sizeof(left)) == 0;
}

/** Samples between keys, at both ends, out of order and with bad arguments. */
static void check_sample(const Stage *s) {
    const MoTechAnimationApi *api = s->api;
    MoTechTransform mid[JOINTS] = {0};
    MoTechTransform end[JOINTS] = {0};
    MoTechTransform again[JOINTS] = {0};
    EXPECT_ANIMATION(s->report, api->sample(api->self, s->clip, 1.0f, mid, JOINTS) == MOTECH_OK);
    EXPECT_ANIMATION(s->report,
                     near(mid[0].position.x, WAY / 2) && near(mid[0].position.y, 2 * BONE));
    MoTechQuat eighth = {0, EIGHTH_SIN, 0, EIGHTH_COS};
    EXPECT_ANIMATION(s->report, same_turn(mid[ARM].rotation, eighth));
    EXPECT_ANIMATION(s->report, near(mid[2].position.y, -BONE) && near(mid[2].scale.x, 1.0f));
    EXPECT_ANIMATION(s->report, api->sample(api->self, s->clip, LENGTH, end, JOINTS) == MOTECH_OK);
    EXPECT_ANIMATION(s->report, near(end[0].position.x, WAY));

    /* the jump back gives the same bits as the first visit */
    EXPECT_ANIMATION(s->report, api->sample(api->self, s->clip, 0.0f, end, JOINTS) == MOTECH_OK);
    EXPECT_ANIMATION(s->report, near(end[0].position.x, 0.0f));
    EXPECT_ANIMATION(s->report, api->sample(api->self, s->clip, 1.0f, again, JOINTS) == MOTECH_OK);
    EXPECT_ANIMATION(s->report, same_bits(mid, again));

    EXPECT_ANIMATION(s->report, api->sample(api->self, s->clip, 2 * LENGTH, again, JOINTS) ==
                                    MOTECH_ERR_INVALID);
    EXPECT_ANIMATION(s->report, api->sample(api->self, s->clip, 1.0f, again, WRONG_COUNT) ==
                                    MOTECH_ERR_INVALID);
    EXPECT_ANIMATION(s->report,
                     api->sample(api->self, UNKNOWN, 1.0f, again, JOINTS) == MOTECH_ERR_NOT_FOUND);
    EXPECT_ANIMATION(s->report, same_bits(mid, again));
}

/** Mixes two poses, masks one joint out and adds a pose on top. */
static void check_blend(const Stage *s) {
    const MoTechAnimationApi *api = s->api;
    MoTechTransform far_pose[JOINTS];
    memcpy(far_pose, s->rest, sizeof(far_pose));
    far_pose[0].position.x = WAY;
    far_pose[ARM].rotation = motech_quat(0, QUARTER_SIN, 0, QUARTER_SIN);
    float mask[JOINTS] = {1, 1, 1, 1, 0};
    MoTechBlendLayer layers[2] = {{s->rest, nullptr, 1.0f, 0}, {far_pose, mask, 1.0f, 0}};
    MoTechTransform out[JOINTS] = {0};
    EXPECT_ANIMATION(s->report,
                     api->blend(api->self, s->skeleton, layers, 2, out, JOINTS) == MOTECH_OK);
    EXPECT_ANIMATION(s->report, near(out[0].position.x, WAY / 2));
    EXPECT_ANIMATION(s->report, same_turn(out[ARM].rotation, s->rest[0].rotation));
    layers[1].joint_weights = nullptr;
    layers[1].additive = 1;
    EXPECT_ANIMATION(s->report,
                     api->blend(api->self, s->skeleton, layers, 2, out, JOINTS) == MOTECH_OK);
    EXPECT_ANIMATION(s->report, near(out[0].position.x, WAY) && near(out[0].position.y, 2 * BONE));
    EXPECT_ANIMATION(s->report, same_turn(out[ARM].rotation, far_pose[ARM].rotation));
    layers[1].weight = -1.0f;
    EXPECT_ANIMATION(s->report, api->blend(api->self, s->skeleton, layers, 2, out, JOINTS) ==
                                    MOTECH_ERR_INVALID);
}

/** Reads places and axes from the matrices of a turned pose. */
static void check_matrices(const Stage *s) {
    const MoTechAnimationApi *api = s->api;
    MoTechTransform pose[JOINTS];
    memcpy(pose, s->rest, sizeof(pose));
    pose[0].rotation = motech_quat(0, QUARTER_SIN, 0, QUARTER_SIN); /* x turns to minus z */
    float m[JOINTS][MOTECH_MATRIX_FLOATS] = {0};
    EXPECT_ANIMATION(s->report,
                     api->model_matrices(api->self, s->skeleton, pose, m, JOINTS) == MOTECH_OK);
    EXPECT_ANIMATION(s->report, near(m[FOOT][PLACE_X + 1], 0.0f)); /* the foot is on the ground */
    EXPECT_ANIMATION(s->report, near(m[ARM][PLACE_X + 2], -BONE));
    EXPECT_ANIMATION(s->report, near(m[0][AXIS_Z_X], 1.0f));
    EXPECT_ANIMATION(s->report, near(m[0][MOTECH_MATRIX_FLOATS - 1], 1.0f));
}

/** The place of a joint in model space. */
static MoTechVec3 place_of(const Stage *s, const MoTechTransform *pose, size_t joint) {
    float m[JOINTS][MOTECH_MATRIX_FLOATS] = {0};
    int rc = s->api->model_matrices(s->api->self, s->skeleton, pose, m, JOINTS);
    EXPECT_ANIMATION(s->report, rc == MOTECH_OK);
    return motech_vec3(m[joint][PLACE_X], m[joint][PLACE_X + 1], m[joint][PLACE_X + 2]);
}

/** Puts the foot on a step, reaches too far, and turns the arm to a target. */
static void check_ik(const Stage *s) {
    const MoTechAnimationApi *api = s->api;
    MoTechTransform pose[JOINTS];
    memcpy(pose, s->rest, sizeof(pose));
    pose[SHIN].rotation = motech_quat_normalize(motech_quat(EIGHTH_SIN, 0, 0, 2));
    MoTechTwoBoneIk leg = {.start = THIGH,
                           .middle = SHIN,
                           .end = FOOT,
                           .target = {0, BONE / 2, BONE / 2},
                           .pole = {0, 0, 1},
                           .middle_axis = {-1, 0, 0},
                           .soften = 1,
                           .weight = 1};
    EXPECT_ANIMATION(s->report, api->two_bone_ik(api->self, s->skeleton, &leg, pose, JOINTS) == 1);
    MoTechVec3 miss = motech_vec3_sub(place_of(s, pose, FOOT), leg.target);
    EXPECT_ANIMATION(s->report, motech_vec3_length(miss) <= NEAR_TARGET);
    EXPECT_ANIMATION(s->report,
                     near(motech_quat_dot(pose[THIGH].rotation, pose[THIGH].rotation), 1.0f));
    leg.target = motech_vec3(0, -WAY, 0);
    EXPECT_ANIMATION(s->report, api->two_bone_ik(api->self, s->skeleton, &leg, pose, JOINTS) == 0);
    leg.middle = ARM; /* the arm is not part of the leg */
    EXPECT_ANIMATION(s->report, api->two_bone_ik(api->self, s->skeleton, &leg, pose, JOINTS) ==
                                    MOTECH_ERR_INVALID);

    MoTechAimIk aim = {.joint = ARM,
                       .target = {BONE, 2 * BONE + BONE, WAY},
                       .pole = {0, 1, 0},
                       .forward = {1, 0, 0},
                       .up = {0, 1, 0},
                       .weight = 1};
    memcpy(pose, s->rest, sizeof(pose));
    EXPECT_ANIMATION(s->report, api->aim_ik(api->self, s->skeleton, &aim, pose, JOINTS) == 1);
    MoTechVec3 along = motech_quat_rotate(pose[ARM].rotation, aim.forward);
    EXPECT_ANIMATION(s->report, near(along.z, 1.0f)); /* the target lies straight ahead on z */
    aim.weight = 2.0f;
    EXPECT_ANIMATION(s->report,
                     api->aim_ik(api->self, s->skeleton, &aim, pose, JOINTS) == MOTECH_ERR_INVALID);
}

int motech_conformance_animation(MoTechConformance *r, const MoTechAnimationApi *api) {
    int rc = motech_animation_api_check(api);
    EXPECT_ANIMATION(r, rc == MOTECH_OK);
    if (rc != MOTECH_OK) {
        return motech_toy_verdict(r);
    }
    Stage s = {.report = r, .api = api};
    make_skeleton(&s);
    if (s.skeleton == 0) {
        return motech_toy_verdict(r);
    }
    make_clip(&s);
    if (s.clip != 0) {
        check_sample(&s);
        EXPECT_ANIMATION(r, api->skeleton_destroy(api->self, s.skeleton) == MOTECH_ERR_READONLY);
    }
    check_blend(&s);
    check_matrices(&s);
    if ((api->capabilities & MOTECH_ANIMATION_CAP_IK) != 0) {
        check_ik(&s);
    }
    EXPECT_ANIMATION(r, api->clip_destroy(api->self, s.clip) == MOTECH_OK);
    EXPECT_ANIMATION(r, api->clip_destroy(api->self, s.clip) == MOTECH_ERR_NOT_FOUND);
    EXPECT_ANIMATION(r, api->skeleton_destroy(api->self, s.skeleton) == MOTECH_OK);
    return motech_toy_verdict(r);
}
