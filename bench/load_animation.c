#include <stdlib.h>
#include <string.h>

#include "bench.h"
#include "motech_ozz.h"

/* 32 characters of 23 joints. For each one a picture samples two places of a clip, blends them,
 * bends one limb to a target and builds the model matrices. */

enum : uint32_t { JOINTS = 23, KEYS = 9, CROWD = 32, PLACES = 120 };

typedef struct Crowd {
    MoTechOzz *plugin;
    MoTechSkeletonId skeleton;
    MoTechClipId clip;
    char names[JOINTS][2];
    MoTechQuatKey turns[JOINTS][KEYS];
    float matrices[CROWD][JOINTS][MOTECH_MATRIX_FLOATS];
    uint64_t digest;
} Crowd;

static void close_crowd(void *state) {
    Crowd *c = state;
    motech_ozz_destroy(c->plugin); /* with its clip and its skeleton */
    free(c);
}

/** A tree in which every joint has two children. */
static bool make_skeleton(Crowd *c, const MoTechAnimationApi *api) {
    MoTechSkeletonJoint joints[JOINTS];
    for (uint32_t i = 0; i < JOINTS; i++) {
        c->names[i][0] = (char)('a' + i);
        joints[i] = (MoTechSkeletonJoint){.name = c->names[i],
                                          .parent = ((int32_t)i + 1) / 2 - 1,
                                          .rest = {{0, 0.25f, 0}, {0, 0, 0, 1}, {1, 1, 1}}};
    }
    const MoTechSkeletonDesc desc = {joints, JOINTS};
    return api->skeleton_create(api->self, &desc, &c->skeleton) == MOTECH_OK;
}

static bool make_clip(Crowd *c, const MoTechAnimationApi *api) {
    MoTechClipTrack tracks[JOINTS] = {0};
    uint32_t seed = 11;
    for (uint32_t i = 0; i < JOINTS; i++) {
        for (uint32_t k = 0; k < KEYS; k++) {
            const float x = (float)(bench_next(&seed) % 7u) - 3.0f;
            const float y = (float)(bench_next(&seed) % 5u) - 2.0f;
            c->turns[i][k] = (MoTechQuatKey){(float)k / (float)(KEYS - 1),
                                             motech_quat_normalize(motech_quat(x, y, 1, 12))};
        }
        tracks[i].rotations = c->turns[i];
        tracks[i].rotation_count = KEYS;
    }
    const MoTechClipDesc desc = {c->skeleton, 1.0f, tracks, JOINTS};
    return api->clip_create(api->self, &desc, &c->clip) == MOTECH_OK;
}

static void *open_crowd(const BenchLoad *) {
    Crowd *c = calloc(1, sizeof *c);
    if (!c) {
        return nullptr;
    }
    c->digest = BENCH_DIGEST;
    if (motech_ozz_create(&c->plugin) != MOTECH_OK ||
        !make_skeleton(c, motech_ozz_api(c->plugin)) || !make_clip(c, motech_ozz_api(c->plugin))) {
        close_crowd(c);
        return nullptr;
    }
    return c;
}

/** Poses one character and returns the failed calls. */
static int pose_one(Crowd *c, const MoTechAnimationApi *api, uint32_t who, float at) {
    MoTechTransform early[JOINTS];
    MoTechTransform late[JOINTS];
    MoTechTransform pose[JOINTS];
    const MoTechBlendLayer layers[] = {{.pose = early, .weight = 1.0f - at},
                                       {.pose = late, .weight = at}};
    const MoTechTwoBoneIk reach = {.start = 1,
                                   .middle = 3,
                                   .end = 7,
                                   .target = {0.1f, 0.6f, 0.1f},
                                   .pole = {0, 0, 1},
                                   .middle_axis = {0, 0, 1},
                                   .soften = 1.0f,
                                   .weight = 1.0f};
    int bad = api->sample(api->self, c->clip, at, early, JOINTS) != MOTECH_OK;
    bad += api->sample(api->self, c->clip, 1.0f - at, late, JOINTS) != MOTECH_OK;
    bad += api->blend(api->self, c->skeleton, layers, 2, pose, JOINTS) != MOTECH_OK;
    bad +=
        api->two_bone_ik(api->self, c->skeleton, &reach, pose, JOINTS) < 0; /* 1 when it reaches */
    bad += api->model_matrices(api->self, c->skeleton, pose, c->matrices[who], JOINTS) != MOTECH_OK;
    return bad;
}

static bool pose_crowd(void *state, uint32_t step) {
    Crowd *c = state;
    const MoTechAnimationApi *api = motech_ozz_api(c->plugin);
    int bad = 0;
    for (uint32_t who = 0; who < CROWD; who++) {
        bad += pose_one(c, api, who, (float)((step + who * 5) % PLACES) / (float)PLACES);
    }
    c->digest = bench_mix(c->digest, c->matrices[step % CROWD], sizeof c->matrices[0]);
    return bad == 0;
}

static bool finish_crowd(void *state, BenchFacts *facts) {
    const Crowd *c = state;
    *facts =
        (BenchFacts){.digest = c->digest,
                     .counters = {{"characters", CROWD}, {"joints", (uint64_t)CROWD * JOINTS}}};
    return true;
}

static const BenchLoad LOADS[] = {{.name = "animation.ozz",
                                   .threads = 1,
                                   .steps = 2 * PLACES,
                                   .rounds = 40,
                                   .smoke_steps = 4,
                                   .open = open_crowd,
                                   .step = pose_crowd,
                                   .finish = finish_crowd,
                                   .close = close_crowd}};

const BenchGroup BENCH_ANIMATION = {"animation", LOADS, sizeof LOADS / sizeof LOADS[0]};
