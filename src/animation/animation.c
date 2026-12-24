#include "motech/animation.h"

#include <math.h>
#include <string.h>

constexpr float UNIT_TOLERANCE = 1.0e-3f;
constexpr uint32_t KNOWN_CAPS = MOTECH_ANIMATION_CAP_EQUAL_BITS | MOTECH_ANIMATION_CAP_IK;

/** True when every component is finite. */
static bool finite3(MoTechVec3 v) {
    return isfinite(v.x) && isfinite(v.y) && isfinite(v.z);
}

/** True for a quaternion of length 1. */
static bool unit4(MoTechQuat q) {
    return fabsf(motech_quat_dot(q, q) - 1.0f) <= UNIT_TOLERANCE;
}

int motech_animation_api_check(const MoTechAnimationApi *api) {
    if (!api) {
        return MOTECH_ERR_INVALID;
    }
    int rc =
        motech_table_check(&api->table, MOTECH_TABLE_BYTES_THROUGH(MoTechAnimationApi, aim_ik));
    if (rc != MOTECH_OK) {
        return rc;
    }
    bool content =
        api->skeleton_create && api->skeleton_destroy && api->clip_create && api->clip_destroy;
    bool poses = api->sample && api->blend && api->model_matrices;
    int solvers = (api->two_bone_ik ? 1 : 0) + (api->aim_ik ? 1 : 0);
    bool ik = solvers == ((api->capabilities & MOTECH_ANIMATION_CAP_IK) != 0 ? 2 : 0);
    bool known = (api->capabilities & ~KNOWN_CAPS) == 0;
    return content && poses && ik && known ? MOTECH_OK : MOTECH_ERR_CONTRACT;
}

bool motech_transforms_valid(const MoTechTransform *pose, size_t joint_count) {
    if (!pose) {
        return false;
    }
    for (size_t i = 0; i < joint_count; i++) {
        if (!finite3(pose[i].position) || !unit4(pose[i].rotation) || !finite3(pose[i].scale)) {
            return false;
        }
    }
    return true;
}

int motech_skeleton_validate(const MoTechSkeletonDesc *desc) {
    if (!desc || !desc->joints || desc->joint_count == 0 ||
        desc->joint_count > MOTECH_SKELETON_MAX_JOINTS) {
        return MOTECH_ERR_INVALID;
    }
    for (size_t i = 0; i < desc->joint_count; i++) {
        const MoTechSkeletonJoint *joint = &desc->joints[i];
        if (!joint->name || !*joint->name || joint->parent < -1 || joint->parent >= (int32_t)i ||
            !motech_transforms_valid(&joint->rest, 1)) {
            return MOTECH_ERR_INVALID;
        }
        for (size_t k = 0; k < i; k++) {
            if (strcmp(desc->joints[k].name, joint->name) == 0) {
                return MOTECH_ERR_EXISTS;
            }
        }
    }
    return MOTECH_OK;
}

/** True when a key time rises above the last one and stays within the clip. */
static bool time_ok(float seconds, float last, float length) {
    return isfinite(seconds) && seconds > last && seconds >= 0.0f && seconds <= length;
}

/** True when the keys of a position or scale list rise in time and are finite. */
static bool vec_keys_ok(const MoTechVec3Key *keys, uint32_t count, float length) {
    if ((keys == nullptr) != (count == 0)) {
        return false;
    }
    float last = -1.0f;
    for (uint32_t i = 0; i < count; i++) {
        if (!time_ok(keys[i].seconds, last, length) || !finite3(keys[i].value)) {
            return false;
        }
        last = keys[i].seconds;
    }
    return true;
}

/** True when the keys of a rotation list rise in time and have unit length. */
static bool quat_keys_ok(const MoTechQuatKey *keys, uint32_t count, float length) {
    if ((keys == nullptr) != (count == 0)) {
        return false;
    }
    float last = -1.0f;
    for (uint32_t i = 0; i < count; i++) {
        if (!time_ok(keys[i].seconds, last, length) || !unit4(keys[i].value)) {
            return false;
        }
        last = keys[i].seconds;
    }
    return true;
}

int motech_clip_validate(const MoTechClipDesc *desc, size_t joint_count) {
    if (!desc || !desc->tracks || desc->track_count != joint_count || !isfinite(desc->seconds) ||
        !(desc->seconds > 0.0f)) {
        return MOTECH_ERR_INVALID;
    }
    for (size_t i = 0; i < desc->track_count; i++) {
        const MoTechClipTrack *track = &desc->tracks[i];
        if (!vec_keys_ok(track->positions, track->position_count, desc->seconds) ||
            !quat_keys_ok(track->rotations, track->rotation_count, desc->seconds) ||
            !vec_keys_ok(track->scales, track->scale_count, desc->seconds)) {
            return MOTECH_ERR_INVALID;
        }
    }
    return MOTECH_OK;
}

/** True when a weight is finite and not below 0. */
static bool weight_ok(float weight) {
    return isfinite(weight) && weight >= 0.0f;
}

int motech_blend_validate(const MoTechBlendLayer *layers, size_t layer_count, size_t joint_count) {
    if (!layers || layer_count == 0 || layer_count > MOTECH_BLEND_MAX_LAYERS) {
        return MOTECH_ERR_INVALID;
    }
    for (size_t i = 0; i < layer_count; i++) {
        const MoTechBlendLayer *layer = &layers[i];
        bool ok = weight_ok(layer->weight) && layer->additive <= 1 &&
                  motech_transforms_valid(layer->pose, joint_count);
        for (size_t j = 0; ok && layer->joint_weights && j < joint_count; j++) {
            ok = weight_ok(layer->joint_weights[j]);
        }
        if (!ok) {
            return MOTECH_ERR_INVALID;
        }
    }
    return MOTECH_OK;
}
