#include "ref_animation.h"

#include <float.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define MAX_JOINTS 16
#define MAX_KEYS 8
#define THE_ID 1u
/* Below this total weight a blended quaternion is scaled up before it is normalized. */
#define SMALL_TOTAL 1.0e-15f

typedef struct Track {
    MoTechVec3Key positions[MAX_KEYS];
    MoTechQuatKey rotations[MAX_KEYS];
    MoTechVec3Key scales[MAX_KEYS];
    uint32_t position_count;
    uint32_t rotation_count;
    uint32_t scale_count;
} Track;

struct RefAnimation {
    size_t joint_count; /* 0 without a skeleton */
    int32_t parents[MAX_JOINTS];
    MoTechTransform rest[MAX_JOINTS];
    float seconds; /* 0 without a clip */
    Track tracks[MAX_JOINTS];
};

static int skeleton_create(void *self, const MoTechSkeletonDesc *desc, MoTechSkeletonId *out) {
    RefAnimation *a = self;
    int rc = motech_skeleton_validate(desc);
    if (rc != MOTECH_OK || !out) {
        return rc != MOTECH_OK ? rc : MOTECH_ERR_INVALID;
    }
    if (a->joint_count != 0 || desc->joint_count > MAX_JOINTS) {
        return MOTECH_ERR_FULL;
    }
    for (size_t i = 0; i < desc->joint_count; i++) {
        a->parents[i] = desc->joints[i].parent;
        a->rest[i] = desc->joints[i].rest;
    }
    a->joint_count = desc->joint_count;
    *out = THE_ID;
    return MOTECH_OK;
}

static int skeleton_destroy(void *self, MoTechSkeletonId id) {
    RefAnimation *a = self;
    if (id != THE_ID || a->joint_count == 0) {
        return MOTECH_ERR_NOT_FOUND;
    }
    if (a->seconds > 0.0f) {
        return MOTECH_ERR_READONLY;
    }
    a->joint_count = 0;
    return MOTECH_OK;
}

/* Tells whether a clip fits the fixed arrays, before anything of it is stored. */
static bool keys_fit(const MoTechClipDesc *desc) {
    for (size_t i = 0; i < desc->track_count; i++) {
        const MoTechClipTrack *t = &desc->tracks[i];
        if (t->position_count > MAX_KEYS || t->rotation_count > MAX_KEYS ||
            t->scale_count > MAX_KEYS) {
            return false;
        }
    }
    return true;
}

static int clip_create(void *self, const MoTechClipDesc *desc, MoTechClipId *out) {
    RefAnimation *a = self;
    if (!desc || !out) {
        return MOTECH_ERR_INVALID;
    }
    if (desc->skeleton != THE_ID || a->joint_count == 0) {
        return MOTECH_ERR_NOT_FOUND;
    }
    int rc = motech_clip_validate(desc, a->joint_count);
    if (rc != MOTECH_OK) {
        return rc;
    }
    /* a second clip would take over the id of the first one */
    if (a->seconds > 0.0f || !keys_fit(desc)) {
        return MOTECH_ERR_FULL;
    }
    for (size_t i = 0; i < desc->track_count; i++) {
        const MoTechClipTrack *from = &desc->tracks[i];
        Track *to = &a->tracks[i];
        for (uint32_t k = 0; k < from->position_count; k++) {
            to->positions[k] = from->positions[k];
        }
        for (uint32_t k = 0; k < from->rotation_count; k++) {
            to->rotations[k] = from->rotations[k];
        }
        for (uint32_t k = 0; k < from->scale_count; k++) {
            to->scales[k] = from->scales[k];
        }
        to->position_count = from->position_count;
        to->rotation_count = from->rotation_count;
        to->scale_count = from->scale_count;
    }
    a->seconds = desc->seconds;
    *out = THE_ID;
    return MOTECH_OK;
}

static int clip_destroy(void *self, MoTechClipId id) {
    RefAnimation *a = self;
    if (id != THE_ID || !(a->seconds > 0.0f)) {
        return MOTECH_ERR_NOT_FOUND;
    }
    a->seconds = 0.0f;
    return MOTECH_OK;
}

static float part(float from, float to, float at) {
    return to > from ? (at - from) / (to - from) : 0.0f;
}

static MoTechVec3 mix3(MoTechVec3 a, MoTechVec3 b, float t) {
    return motech_vec3_add(motech_vec3_scale(a, 1.0f - t), motech_vec3_scale(b, t));
}

static MoTechQuat add4(MoTechQuat sum, MoTechQuat q, float weight) {
    float w = motech_quat_dot(sum, q) < 0.0f ? -weight : weight;
    return motech_quat(sum.x + q.x * w, sum.y + q.y * w, sum.z + q.z * w, sum.w + q.w * w);
}

static MoTechVec3 vec_at(const MoTechVec3Key *keys, uint32_t count, float at, MoTechVec3 rest) {
    if (count == 0) {
        return rest;
    }
    uint32_t k = 0;
    while (k + 1 < count && keys[k + 1].seconds <= at) {
        k++;
    }
    uint32_t next = k + 1 < count ? k + 1 : k;
    float t = at > keys[k].seconds ? part(keys[k].seconds, keys[next].seconds, at) : 0.0f;
    return mix3(keys[k].value, keys[next].value, t);
}

static MoTechQuat quat_at(const MoTechQuatKey *keys, uint32_t count, float at, MoTechQuat rest) {
    if (count == 0) {
        return rest;
    }
    uint32_t k = 0;
    while (k + 1 < count && keys[k + 1].seconds <= at) {
        k++;
    }
    uint32_t next = k + 1 < count ? k + 1 : k;
    float t = at > keys[k].seconds ? part(keys[k].seconds, keys[next].seconds, at) : 0.0f;
    MoTechQuat sum = add4(motech_quat(0, 0, 0, 0), keys[k].value, 1.0f - t);
    return motech_quat_normalize(add4(sum, keys[next].value, t));
}

static int sample(void *self, MoTechClipId id, float seconds, MoTechTransform *pose, size_t count) {
    const RefAnimation *a = self;
    if (id != THE_ID || !(a->seconds > 0.0f)) {
        return MOTECH_ERR_NOT_FOUND;
    }
    if (!pose || count != a->joint_count || !(seconds >= 0.0f) || seconds > a->seconds) {
        return MOTECH_ERR_INVALID;
    }
    for (size_t i = 0; i < count; i++) {
        const Track *t = &a->tracks[i];
        const MoTechTransform *rest = &a->rest[i];
        pose[i].position = vec_at(t->positions, t->position_count, seconds, rest->position);
        pose[i].rotation = quat_at(t->rotations, t->rotation_count, seconds, rest->rotation);
        pose[i].scale = vec_at(t->scales, t->scale_count, seconds, rest->scale);
    }
    return MOTECH_OK;
}

/* Adds the additive layers of one joint onto its blended place. */
static void add_layers(const RefAnimation *a, const MoTechBlendLayer *layers, size_t layer_count,
                       size_t j, MoTechTransform *out) {
    for (size_t i = 0; i < layer_count; i++) {
        if (!layers[i].additive) {
            continue;
        }
        float w = layers[i].weight * (layers[i].joint_weights ? layers[i].joint_weights[j] : 1.0f);
        const MoTechTransform *p = &layers[i].pose[j];
        MoTechVec3 moved = motech_vec3_sub(p->position, a->rest[j].position);
        out->position = motech_vec3_add(out->position, motech_vec3_scale(moved, w));
        MoTechQuat turn = motech_quat_mul(p->rotation, motech_quat_inverse(a->rest[j].rotation));
        MoTechQuat some = motech_quat_normalize(
            add4(motech_quat(0, 0, 0, 1.0f - w), turn, w)); /* a share of the turn */
        out->rotation = motech_quat_normalize(motech_quat_mul(some, out->rotation));
    }
}

static int blend(void *self, MoTechSkeletonId id, const MoTechBlendLayer *layers,
                 size_t layer_count, MoTechTransform *pose, size_t count) {
    const RefAnimation *a = self;
    if (id != THE_ID || a->joint_count == 0) {
        return MOTECH_ERR_NOT_FOUND;
    }
    if (!pose || count != a->joint_count ||
        motech_blend_validate(layers, layer_count, count) != MOTECH_OK) {
        return MOTECH_ERR_INVALID;
    }
    MoTechTransform mixed[MAX_JOINTS]; /* a result that overflowed never reaches the caller */
    for (size_t j = 0; j < count; j++) {
        float total = 0.0f;
        MoTechTransform sum = {{0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0}};
        for (size_t i = 0; i < layer_count; i++) {
            const MoTechBlendLayer *l = &layers[i];
            float w = l->weight * (l->joint_weights ? l->joint_weights[j] : 1.0f);
            if (l->additive) {
                continue;
            }
            total += w;
            sum.position = motech_vec3_add(sum.position, motech_vec3_scale(l->pose[j].position, w));
            sum.rotation = add4(sum.rotation, l->pose[j].rotation, w);
            sum.scale = motech_vec3_add(sum.scale, motech_vec3_scale(l->pose[j].scale, w));
        }
        MoTechTransform out = a->rest[j];
        /* the reciprocal of a subnormal total overflows, so such weights count as none */
        if (total >= FLT_MIN) {
            out.position = motech_vec3_scale(sum.position, 1.0f / total);
            MoTechQuat turn = sum.rotation;
            if (total < SMALL_TOTAL) { /* its squared length would underflow to nothing */
                turn = motech_quat(turn.x / total, turn.y / total, turn.z / total, turn.w / total);
            }
            out.rotation = motech_quat_normalize(turn);
            out.scale = motech_vec3_scale(sum.scale, 1.0f / total);
        }
        add_layers(a, layers, layer_count, j, &out);
        mixed[j] = out;
    }
    if (!motech_transforms_valid(mixed, count)) {
        return MOTECH_ERR_INVALID;
    }
    memcpy(pose, mixed, count * sizeof(mixed[0]));
    return MOTECH_OK;
}

static void put_column(float *m, int column, MoTechVec3 v, float last) {
    size_t at = (size_t)column * 4;
    m[at] = v.x;
    m[at + 1] = v.y;
    m[at + 2] = v.z;
    m[at + 3] = last;
}

static bool matrices_finite(const float (*matrices)[MOTECH_MATRIX_FLOATS], size_t count) {
    for (size_t i = 0; i < count; i++) {
        for (size_t k = 0; k < MOTECH_MATRIX_FLOATS; k++) {
            if (!isfinite(matrices[i][k])) {
                return false;
            }
        }
    }
    return true;
}

static int model_matrices(void *self, MoTechSkeletonId id, const MoTechTransform *pose,
                          float (*matrices)[MOTECH_MATRIX_FLOATS], size_t count) {
    const RefAnimation *a = self;
    if (id != THE_ID || a->joint_count == 0) {
        return MOTECH_ERR_NOT_FOUND;
    }
    if (!matrices || count != a->joint_count || !motech_transforms_valid(pose, count)) {
        return MOTECH_ERR_INVALID;
    }
    MoTechPose model[MAX_JOINTS]; /* the reference passes no scale on to a child */
    float made[MAX_JOINTS][MOTECH_MATRIX_FLOATS];
    for (size_t i = 0; i < count; i++) {
        MoTechPose p = {pose[i].position, pose[i].rotation};
        if (a->parents[i] >= 0) {
            const MoTechPose *up = &model[a->parents[i]];
            p.position =
                motech_vec3_add(up->position, motech_quat_rotate(up->rotation, p.position));
            p.rotation = motech_quat_mul(up->rotation, p.rotation);
        }
        model[i] = p;
        MoTechVec3 s = pose[i].scale;
        put_column(made[i], 0, motech_quat_rotate(p.rotation, motech_vec3(s.x, 0, 0)), 0);
        put_column(made[i], 1, motech_quat_rotate(p.rotation, motech_vec3(0, s.y, 0)), 0);
        put_column(made[i], 2, motech_quat_rotate(p.rotation, motech_vec3(0, 0, s.z)), 0);
        put_column(made[i], 3, p.position, 1);
    }
    /* finite joints far apart still overflow when the chain is multiplied out */
    if (!matrices_finite((const float (*)[MOTECH_MATRIX_FLOATS])made, count)) {
        return MOTECH_ERR_INVALID;
    }
    memcpy(matrices, made, count * sizeof(made[0]));
    return MOTECH_OK;
}

RefAnimation *ref_animation_create(void) {
    return calloc(1, sizeof(RefAnimation));
}

void ref_animation_destroy(RefAnimation *animation) {
    free(animation);
}

void ref_animation_api(RefAnimation *animation, MoTechAnimationApi *out) {
    *out = (MoTechAnimationApi){.table = MOTECH_TABLE_HEADER(MoTechAnimationApi),
                                .self = animation,
                                .skeleton_create = skeleton_create,
                                .skeleton_destroy = skeleton_destroy,
                                .clip_create = clip_create,
                                .clip_destroy = clip_destroy,
                                .sample = sample,
                                .blend = blend,
                                .model_matrices = model_matrices};
}
