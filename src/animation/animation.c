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

/** True when the capabilities are known and the table has both IK solvers exactly when it says so.
 */
static bool capabilities_ok(const MoTechAnimationApi *api) {
    int solvers = (api->two_bone_ik != nullptr) + (api->aim_ik != nullptr);
    bool ik = solvers == ((api->capabilities & MOTECH_ANIMATION_CAP_IK) != 0 ? 2 : 0);
    return ik && (api->capabilities & ~KNOWN_CAPS) == 0;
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
    bool skeletons = api->skeleton_create && api->skeleton_destroy;
    bool content = skeletons && api->clip_create && api->clip_destroy;
    bool poses = api->sample && api->blend && api->model_matrices;
    return content && poses && capabilities_ok(api) ? MOTECH_OK : MOTECH_ERR_CONTRACT;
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

/** True when an earlier joint has the name of the joint at the index. */
static bool name_repeats(const MoTechSkeletonDesc *desc, size_t index) {
    for (size_t k = 0; k < index; k++) {
        if (strcmp(desc->joints[k].name, desc->joints[index].name) == 0) {
            return true;
        }
    }
    return false;
}

int motech_skeleton_validate(const MoTechSkeletonDesc *desc) {
    bool empty = !desc || !desc->joints || desc->joint_count == 0;
    if (empty || desc->joint_count > MOTECH_SKELETON_MAX_JOINTS) {
        return MOTECH_ERR_INVALID;
    }
    for (size_t i = 0; i < desc->joint_count; i++) {
        const MoTechSkeletonJoint *joint = &desc->joints[i];
        bool unnamed = !joint->name || !*joint->name;
        bool misparented = joint->parent < -1 || joint->parent >= (int32_t)i;
        if (unnamed || misparented || !motech_transforms_valid(&joint->rest, 1)) {
            return MOTECH_ERR_INVALID;
        }
        if (name_repeats(desc, i)) {
            return MOTECH_ERR_EXISTS;
        }
    }
    return MOTECH_OK;
}

/** True when a key time rises above the last one and stays within the clip. */
static bool time_ok(float seconds, float last, float length) {
    bool rising = isfinite(seconds) && seconds > last;
    return rising && seconds >= 0.0f && seconds <= length;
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
    bool mismatched = !desc || !desc->tracks || desc->track_count != joint_count;
    if (mismatched || !isfinite(desc->seconds) || !(desc->seconds > 0.0f)) {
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

/** True when a weight or a time is finite and not below 0. */
static bool from_zero(float value) {
    return isfinite(value) && value >= 0.0f;
}

int motech_blend_validate(const MoTechBlendLayer *layers, size_t layer_count, size_t joint_count) {
    if (!layers || layer_count == 0 || layer_count > MOTECH_BLEND_MAX_LAYERS) {
        return MOTECH_ERR_INVALID;
    }
    for (size_t i = 0; i < layer_count; i++) {
        const MoTechBlendLayer *layer = &layers[i];
        bool ok = from_zero(layer->weight) && layer->additive <= 1 &&
                  motech_transforms_valid(layer->pose, joint_count);
        for (size_t j = 0; ok && layer->joint_weights && j < joint_count; j++) {
            ok = from_zero(layer->joint_weights[j]);
        }
        if (!ok) {
            return MOTECH_ERR_INVALID;
        }
    }
    return MOTECH_OK;
}

/* ---- the part of the tick state ---- */

constexpr size_t WORD = sizeof(uint32_t);
static_assert(sizeof(MoTechClipCursor) % sizeof(uint32_t) == 0 &&
              sizeof(float) == sizeof(uint32_t));
static_assert(sizeof(MoTechTransform) % sizeof(uint32_t) == 0);

/** The words of all cursors, which come before those of the pose. */
static size_t cursor_words(const MoTechAnimationState *state) {
    return state->cursor_count * (sizeof(MoTechClipCursor) / WORD);
}

/** The words of the whole part. */
static size_t state_words(const MoTechAnimationState *state) {
    return cursor_words(state) + state->joint_count * (sizeof(MoTechTransform) / WORD);
}

/** The place of a word in the arrays of the game. */
static uint8_t *word_place(const MoTechAnimationState *state, size_t index) {
    void *cursors = state->cursors;
    void *pose = state->pose;
    const size_t first = cursor_words(state);
    return index < first ? (uint8_t *)cursors + index * WORD
                         : (uint8_t *)pose + (index - first) * WORD;
}

/** Saves every word with its lowest byte first. */
static int save_animation(void *self, void *bytes, size_t capacity, size_t *size) {
    const MoTechAnimationState *state = self;
    const size_t words = state_words(state);
    if (words * WORD > capacity) {
        return MOTECH_ERR_FULL;
    }
    uint8_t *out = bytes;
    for (size_t i = 0; i < words; i++) {
        uint32_t word = 0;
        memcpy(&word, word_place(state, i), WORD);
        motech_state_put_u32(out + i * WORD, word);
    }
    *size = words * WORD;
    return MOTECH_OK;
}

/** The float in a word of a saved form. */
static float saved_float(const uint8_t *in, size_t index) {
    const uint32_t word = motech_state_get_u32(in + index * WORD);
    float value = 0.0f;
    memcpy(&value, &word, WORD);
    return value;
}

/** True when every saved word is one that its cursor or its joint can hold. */
static bool saved_ok(const MoTechAnimationState *state, const uint8_t *in) {
    for (size_t first = 0; first < cursor_words(state); first += sizeof(MoTechClipCursor) / WORD) {
        const size_t seconds = first + offsetof(MoTechClipCursor, seconds) / WORD;
        const size_t weight = first + offsetof(MoTechClipCursor, weight) / WORD;
        const size_t additive = first + offsetof(MoTechClipCursor, additive) / WORD;
        if (!from_zero(saved_float(in, seconds)) || !from_zero(saved_float(in, weight)) ||
            motech_state_get_u32(in + additive * WORD) > 1) {
            return false;
        }
    }
    for (size_t i = cursor_words(state); i < state_words(state); i++) {
        if (!isfinite(saved_float(in, i))) {
            return false;
        }
    }
    return true;
}

/** Restores every word, or none when one of them cannot be held. */
static int restore_animation(void *self, const void *bytes, size_t size) {
    const MoTechAnimationState *state = self;
    const size_t words = state_words(state);
    const uint8_t *in = bytes;
    if (words * WORD != size || !saved_ok(state, in)) {
        return MOTECH_ERR_FORMAT;
    }
    for (size_t i = 0; i < words; i++) {
        const uint32_t word = motech_state_get_u32(in + i * WORD);
        memcpy(word_place(state, i), &word, WORD);
    }
    return MOTECH_OK;
}

/** Digests every word in its saved form. */
static int hash_animation(void *self, uint64_t *out) {
    const MoTechAnimationState *state = self;
    uint64_t hash = MOTECH_STATE_HASH_START;
    for (size_t i = 0; i < state_words(state); i++) {
        uint32_t word = 0;
        uint8_t text[sizeof(word)];
        memcpy(&word, word_place(state, i), WORD);
        motech_state_put_u32(text, word);
        hash = motech_state_mix(hash, text, sizeof(text));
    }
    *out = hash;
    return MOTECH_OK;
}

int motech_animation_state_part(MoTechAnimationState *state, MoTechStatePart *out) {
    if (!state || !out) {
        return MOTECH_ERR_INVALID;
    }
    bool no_cursors = state->cursor_count > 0 && !state->cursors;
    bool no_pose = state->joint_count > 0 && !state->pose;
    if (no_cursors || no_pose) {
        return MOTECH_ERR_INVALID;
    }
    /* in 64 bits, since two counts of 32 bits pass the range of a 32 bit size */
    const uint64_t bytes = (uint64_t)state->cursor_count * sizeof(MoTechClipCursor) +
                           (uint64_t)state->joint_count * sizeof(MoTechTransform);
    if (bytes == 0 || bytes > MOTECH_STATE_PART_MAX_BYTES) {
        return MOTECH_ERR_INVALID;
    }
    *out = (MoTechStatePart){.name = "animation",
                             .self = state,
                             .max_bytes = (size_t)bytes,
                             .save = save_animation,
                             .restore = restore_animation,
                             .hash = hash_animation};
    return MOTECH_OK;
}
