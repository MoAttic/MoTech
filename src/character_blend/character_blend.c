#include "motech/character_blend.h"

#include <math.h>
#include <string.h>

/* Only sums, products, quotients and square roots make a result here. Every processor rounds these
 * the same way, so the build without fused multiply add gives equal bits. */

constexpr float UNIT_TOLERANCE = 1.0e-3f;
/* A length below this has no direction. */
constexpr float TINY = 1.0e-6f;
constexpr float HALF_TURN_DOT = -0.999999f;
/* A dead_ticks value past the death ticks of every config. */
constexpr uint32_t SETTLED = MOTECH_CHARACTER_BLEND_MAX_TICKS + 1u;
constexpr size_t WORD = sizeof(uint32_t);
constexpr size_t RECORD_WORDS = sizeof(MoTechCharacterBlend) / sizeof(uint32_t);

/* The words of a record before its flinch timers. */
constexpr size_t HEAD_WORDS = 4;
static_assert(RECORD_WORDS == HEAD_WORDS + MOTECH_RAGDOLL_MAX_JOINTS &&
                  sizeof(MoTechCharacterBlend) % sizeof(uint32_t) == 0,
              "the record has no padding");

/* ---- checks ---- */

/** True when every component is finite. */
static bool finite3(MoTechVec3 v) {
    return isfinite(v.x) && isfinite(v.y) && isfinite(v.z);
}

/** True for a quaternion of length 1. */
static bool unit4(MoTechQuat q) {
    return fabsf(motech_quat_dot(q, q) - 1.0f) <= UNIT_TOLERANCE;
}

/** True for a vector of length 1. */
static bool unit3(MoTechVec3 v) {
    return fabsf(motech_vec3_dot(v, v) - 1.0f) <= UNIT_TOLERANCE;
}

/** True for a place with a finite position and a unit rotation. */
static bool pose_ok(const MoTechPose *pose) {
    return finite3(pose->position) && unit4(pose->rotation);
}

/** True for a finite number above 0. */
static bool positive(float value) {
    return isfinite(value) && value > 0.0f;
}

/** True for a weight from 0 to 1. */
static bool weight_ok(float weight) {
    return isfinite(weight) && weight >= 0.0f && weight <= 1.0f;
}

/** True when the ticks of a death and a flinch are in range and the limbs end before the body. */
static bool ticks_ok(const MoTechCharacterBlendConfig *config) {
    bool limbs = config->death_limb_ticks >= 1 && config->death_limb_ticks < config->death_ticks;
    bool flinches =
        config->flinch_ticks >= 1 && config->flinch_ticks <= MOTECH_CHARACTER_BLEND_MAX_TICKS;
    return limbs && flinches && config->death_ticks <= MOTECH_CHARACTER_BLEND_MAX_TICKS;
}

int motech_character_blend_config_check(const MoTechCharacterBlendConfig *config) {
    if (!config) {
        return MOTECH_ERR_INVALID;
    }
    bool flinch = weight_ok(config->flinch_strength) && config->flinch_strength < 1.0f;
    bool damped = isfinite(config->damping_ratio) && config->damping_ratio >= 0.0f;
    bool motor = positive(config->hertz) && positive(config->max_torque) && damped;
    return ticks_ok(config) && flinch && motor ? MOTECH_OK : MOTECH_ERR_INVALID;
}

int motech_character_blend_profile(const MoTechRagdollProfile *profile, MoTechTickRate rate,
                                   MoTechCharacterBlendConfig *config) {
    uint32_t death = 0;
    uint32_t limb = 0;
    if (!config || motech_ragdoll_profile_validate(profile) != MOTECH_OK) {
        return MOTECH_ERR_INVALID;
    }
    bool counted =
        motech_physics_seconds_to_ticks(rate, profile->death_seconds, &death) == MOTECH_OK &&
        motech_physics_seconds_to_ticks(rate, profile->limb_seconds, &limb) == MOTECH_OK;
    bool fits = limb < death && death <= MOTECH_CHARACTER_BLEND_MAX_TICKS;
    if (!counted || !fits) {
        return MOTECH_ERR_INVALID;
    }
    config->death_ticks = death;
    config->death_limb_ticks = limb;
    config->hertz = profile->drive_hertz;
    config->damping_ratio = profile->drive_damping_ratio;
    config->max_torque = profile->drive_max_torque;
    return MOTECH_OK;
}

int motech_character_rig_check(const MoTechCharacterRig *rig) {
    bool empty = !rig || !rig->parents || rig->joint_count == 0;
    if (empty || rig->joint_count > MOTECH_RAGDOLL_MAX_JOINTS || rig->parents[0] != -1) {
        return MOTECH_ERR_INVALID;
    }
    for (uint32_t i = 1; i < rig->joint_count; i++) {
        if (rig->parents[i] < 0 || rig->parents[i] >= (int32_t)i) {
            return MOTECH_ERR_INVALID;
        }
    }
    return MOTECH_OK;
}

/** True when the flinch timers are in range, and all 0 for a record that cannot flinch. */
static bool flinch_ok(const MoTechCharacterBlend *blend) {
    const bool can = blend->enabled == 1 && blend->phase == MOTECH_CHARACTER_ALIVE;
    const uint32_t most = can ? MOTECH_CHARACTER_BLEND_MAX_TICKS : 0;
    for (size_t i = 0; i < MOTECH_RAGDOLL_MAX_JOINTS; i++) {
        if (blend->flinch[i] > most) {
            return false;
        }
    }
    return true;
}

/** True when the ticks and the struck joint of a record fit its phase. */
static bool phase_ok(const MoTechCharacterBlend *blend) {
    bool alive =
        blend->phase == MOTECH_CHARACTER_ALIVE && blend->dead_ticks == 0 && blend->struck == -1;
    bool settled = blend->dead_ticks == SETTLED && blend->struck == -1;
    bool limp = blend->enabled == 1 || settled;
    bool dead = blend->phase == MOTECH_CHARACTER_DEAD && blend->dead_ticks <= SETTLED && limp;
    return alive || dead;
}

/** True for a record that the functions of the header can write. */
static bool record_ok(const MoTechCharacterBlend *blend) {
    bool unset = !blend || blend->enabled > 1;
    if (unset || blend->struck < -1 || blend->struck >= MOTECH_RAGDOLL_MAX_JOINTS) {
        return false;
    }
    return phase_ok(blend) && flinch_ok(blend);
}

/** True when the layer is on and the character lives, which is when the IK works. */
static bool living(const MoTechCharacterBlend *blend) {
    return blend->enabled == 1 && blend->phase == MOTECH_CHARACTER_ALIVE;
}

/* ---- the record ---- */

/** Drops every timer and the struck joint. */
static void clear_timers(MoTechCharacterBlend *blend) {
    memset(blend->flinch, 0, sizeof(blend->flinch));
    blend->struck = -1;
}

int motech_character_blend_init(MoTechCharacterBlend *blend, uint32_t enabled) {
    if (!blend || enabled > 1) {
        return MOTECH_ERR_INVALID;
    }
    *blend = (MoTechCharacterBlend){
        .enabled = enabled, .phase = MOTECH_CHARACTER_ALIVE, .dead_ticks = 0, .struck = -1};
    return MOTECH_OK;
}

int motech_character_blend_enable(MoTechCharacterBlend *blend, uint32_t enabled) {
    if (!record_ok(blend) || enabled > 1) {
        return MOTECH_ERR_INVALID;
    }
    if (enabled == 0) {
        clear_timers(blend);
        blend->dead_ticks = blend->phase == MOTECH_CHARACTER_DEAD ? SETTLED : 0;
    }
    blend->enabled = enabled;
    return MOTECH_OK;
}

int motech_character_blend_kill(MoTechCharacterBlend *blend, const MoTechCharacterRig *rig,
                                int32_t joint) {
    bool unsound = !record_ok(blend) || motech_character_rig_check(rig) != MOTECH_OK;
    if (unsound || joint < -1 || joint >= (int32_t)rig->joint_count) {
        return MOTECH_ERR_INVALID;
    }
    if (blend->phase == MOTECH_CHARACTER_DEAD) {
        return 0;
    }
    clear_timers(blend);
    blend->phase = MOTECH_CHARACTER_DEAD;
    if (blend->enabled == 0) {
        blend->dead_ticks = SETTLED;
        return 0;
    }
    blend->struck = joint;
    return 1;
}

/** Marks a joint and every joint below it. A joint outside the rig marks none. */
static void mark_limb(const MoTechCharacterRig *rig, int32_t joint, bool *limb) {
    for (uint32_t i = 0; i < rig->joint_count; i++) {
        const int32_t parent = rig->parents[i];
        const bool below = parent >= 0 && limb[parent];
        limb[i] = (int32_t)i == joint || below;
    }
}

int motech_character_blend_hit(MoTechCharacterBlend *blend, const MoTechCharacterRig *rig,
                               const MoTechCharacterBlendConfig *config, int32_t joint) {
    bool unsound = !record_ok(blend) || motech_character_rig_check(rig) != MOTECH_OK ||
                   motech_character_blend_config_check(config) != MOTECH_OK;
    if (unsound || joint < 0 || joint >= (int32_t)rig->joint_count) {
        return MOTECH_ERR_INVALID;
    }
    if (!living(blend)) {
        return 0;
    }
    bool limb[MOTECH_RAGDOLL_MAX_JOINTS] = {false};
    mark_limb(rig, joint, limb);
    for (uint32_t i = 0; i < rig->joint_count; i++) {
        if (limb[i]) {
            blend->flinch[i] = config->flinch_ticks;
        }
    }
    return 1;
}

int motech_character_blend_step(MoTechCharacterBlend *blend,
                                const MoTechCharacterBlendConfig *config) {
    if (!record_ok(blend) || motech_character_blend_config_check(config) != MOTECH_OK) {
        return MOTECH_ERR_INVALID;
    }
    if (blend->enabled == 0) {
        return MOTECH_OK;
    }
    if (blend->phase == MOTECH_CHARACTER_DEAD) {
        if (blend->dead_ticks <= config->death_ticks) {
            blend->dead_ticks++;
        }
        return MOTECH_OK;
    }
    for (size_t i = 0; i < MOTECH_RAGDOLL_MAX_JOINTS; i++) {
        if (blend->flinch[i] > 0) {
            blend->flinch[i]--;
        }
    }
    return MOTECH_OK;
}

int motech_character_blend_active(const MoTechCharacterBlend *blend,
                                  const MoTechCharacterBlendConfig *config) {
    if (!record_ok(blend) || motech_character_blend_config_check(config) != MOTECH_OK) {
        return MOTECH_ERR_INVALID;
    }
    if (blend->enabled == 0) {
        return 0;
    }
    if (blend->phase == MOTECH_CHARACTER_DEAD) {
        return blend->dead_ticks <= config->death_ticks ? 1 : 0;
    }
    for (size_t i = 0; i < MOTECH_RAGDOLL_MAX_JOINTS; i++) {
        if (blend->flinch[i] > 0) {
            return 1;
        }
    }
    return 0;
}

/* ---- the strengths and the drive ---- */

/** True when a frame names a sound rig, config and record. */
static bool frame_ok(const MoTechCharacterFrame *frame) {
    bool rigged = frame && motech_character_rig_check(frame->rig) == MOTECH_OK;
    return rigged && motech_character_blend_config_check(frame->config) == MOTECH_OK &&
           record_ok(frame->blend);
}

/** True when a frame also holds a sound animation pose. */
static bool animated_ok(const MoTechCharacterFrame *frame) {
    if (!frame_ok(frame) || !frame->animation) {
        return false;
    }
    for (uint32_t i = 0; i < frame->rig->joint_count; i++) {
        if (!pose_ok(&frame->animation[i])) {
            return false;
        }
    }
    return true;
}

/** The strength of a joint in a death, which falls to 0 sooner in the struck limb. */
static float death_strength(const MoTechCharacterFrame *frame, bool struck) {
    const uint32_t length = struck ? frame->config->death_limb_ticks : frame->config->death_ticks;
    const uint32_t run = frame->blend->dead_ticks;
    return run >= length ? 0.0f : (float)(length - run) / (float)length;
}

/** The strength of a joint of a living character, which rises back to 1 after a hit. */
static float flinch_strength(const MoTechCharacterFrame *frame, uint32_t joint) {
    const uint32_t length = frame->config->flinch_ticks;
    const uint32_t stored = frame->blend->flinch[joint];
    const uint32_t left = stored < length ? stored : length;
    const float lost = 1.0f - frame->config->flinch_strength;
    return 1.0f - lost * ((float)left / (float)length);
}

/** Writes the strength of every joint of a sound frame. */
static void fill_strengths(const MoTechCharacterFrame *frame, float *strengths) {
    const bool dead = frame->blend->phase == MOTECH_CHARACTER_DEAD;
    bool limb[MOTECH_RAGDOLL_MAX_JOINTS] = {false};
    mark_limb(frame->rig, frame->blend->struck, limb);
    for (uint32_t i = 0; i < frame->rig->joint_count; i++) {
        strengths[i] = dead ? death_strength(frame, limb[i]) : flinch_strength(frame, i);
    }
}

int motech_character_blend_strengths(const MoTechCharacterFrame *frame, float *strengths) {
    if (!frame_ok(frame) || !strengths) {
        return MOTECH_ERR_INVALID;
    }
    fill_strengths(frame, strengths);
    return MOTECH_OK;
}

/** Writes the rotation of each joint of the animation in the space of its parent. */
static void fill_targets(const MoTechCharacterFrame *frame, MoTechQuat *targets) {
    targets[0] = motech_quat_identity();
    for (uint32_t i = 1; i < frame->rig->joint_count; i++) {
        const MoTechQuat parent = frame->animation[frame->rig->parents[i]].rotation;
        targets[i] = motech_quat_normalize(
            motech_quat_mul(motech_quat_inverse(parent), frame->animation[i].rotation));
    }
}

/** Sets the root body of a living character to the root of its animation, at rest. */
static int pin_root(const MoTechCharacterFrame *frame, const MoTechCharacterWorld *world) {
    const MoTechBodyState state = {.position = frame->animation[0].position,
                                   .rotation = frame->animation[0].rotation,
                                   .velocity = motech_vec3(0.0f, 0.0f, 0.0f),
                                   .spin = motech_vec3(0.0f, 0.0f, 0.0f),
                                   .resting = 0};
    return world->api->body_set_state(world->world, frame->root, &state);
}

int motech_character_blend_apply(const MoTechCharacterFrame *frame,
                                 const MoTechCharacterWorld *world, MoTechRagdollId ragdoll) {
    bool unplaced = !world || !world->api || !world->world;
    if (!animated_ok(frame) || unplaced) {
        return MOTECH_ERR_INVALID;
    }
    const int active = motech_character_blend_active(frame->blend, frame->config);
    if (active != 1) {
        return active;
    }
    const MoTechPhysicsApi *api = world->api;
    if (!api->ragdoll_drive || !api->body_set_state) {
        return MOTECH_ERR_UNSUPPORTED;
    }
    MoTechQuat targets[MOTECH_RAGDOLL_MAX_JOINTS];
    float strengths[MOTECH_RAGDOLL_MAX_JOINTS];
    fill_targets(frame, targets);
    fill_strengths(frame, strengths);
    if (frame->blend->phase == MOTECH_CHARACTER_ALIVE) {
        const int pinned = pin_root(frame, world);
        if (pinned != MOTECH_OK) {
            return pinned;
        }
    }
    const MoTechRagdollDrive drive = {.targets = targets,
                                      .strengths = strengths,
                                      .joint_count = frame->rig->joint_count,
                                      .hertz = frame->config->hertz,
                                      .damping_ratio = frame->config->damping_ratio,
                                      .max_torque = frame->config->max_torque};
    const int driven = api->ragdoll_drive(world->world, ragdoll, &drive);
    return driven == MOTECH_OK ? 1 : driven;
}

/* ---- the death handoff ---- */

/** True for a release that names one body for each joint and sound vectors. */
static bool release_ok(const MoTechCharacterRelease *release, uint32_t joint_count) {
    if (!release || !release->bones || release->count != joint_count) {
        return false;
    }
    if (!finite3(release->velocity) || !finite3(release->topple) || !unit3(release->up)) {
        return false;
    }
    const float length = motech_vec3_length(release->topple);
    return positive(length) &&
           fabsf(motech_vec3_dot(release->topple, release->up)) <= UNIT_TOLERANCE * length;
}

/** Moves the bones of a ragdoll onto the animation root and gives them their death velocities. */
static int let_go(const MoTechCharacterFrame *frame, const MoTechCharacterWorld *world,
                  const MoTechCharacterRelease *release) {
    MoTechBodyState states[MOTECH_RAGDOLL_MAX_JOINTS];
    float lowest = 0.0f;
    float highest = 0.0f;
    for (uint32_t i = 0; i < release->count; i++) {
        const int read = world->api->body_state(world->world, release->bones[i], &states[i]);
        if (read != MOTECH_OK) {
            return read;
        }
        const float height = motech_vec3_dot(states[i].position, release->up);
        lowest = i == 0 || height < lowest ? height : lowest;
        highest = i == 0 || height > highest ? height : highest;
    }
    const MoTechVec3 step = motech_vec3_sub(frame->animation[0].position, states[0].position);
    const MoTechVec3 root = states[0].velocity;
    for (uint32_t i = 0; i < release->count; i++) {
        MoTechBodyState next = states[i];
        next.resting = 0; /* a corpse that slept falls again */
        const float height = motech_vec3_dot(next.position, release->up) - lowest;
        const float share = highest > lowest ? height / (highest - lowest) : 1.0f;
        next.position = motech_vec3_add(next.position, step);
        next.velocity = motech_vec3_add(
            motech_vec3_add(release->velocity, motech_vec3_sub(next.velocity, root)),
            motech_vec3_scale(release->topple, share));
        const int set = world->api->body_set_state(world->world, release->bones[i], &next);
        if (set != MOTECH_OK) {
            return set;
        }
    }
    return 1;
}

int motech_character_blend_release(const MoTechCharacterFrame *frame,
                                   const MoTechCharacterWorld *world,
                                   const MoTechCharacterRelease *release) {
    bool unplaced = !world || !world->api || !world->world;
    if (!animated_ok(frame) || unplaced || !release_ok(release, frame->rig->joint_count)) {
        return MOTECH_ERR_INVALID;
    }
    const MoTechCharacterBlend *blend = frame->blend;
    /* dead_ticks is 0 for a living character and in the tick of its death */
    return blend->enabled == 1 && blend->dead_ticks == 0 ? let_go(frame, world, release) : 0;
}

/** The shortest mix of two unit rotations, `weight` of the way from a to b. */
static MoTechQuat mix_quat(MoTechQuat a, MoTechQuat b, float weight) {
    const float sign = motech_quat_dot(a, b) < 0.0f ? -1.0f : 1.0f;
    const float keep = 1.0f - weight;
    const float take = weight * sign;
    return motech_quat_normalize(motech_quat(a.x * keep + b.x * take, a.y * keep + b.y * take,
                                             a.z * keep + b.z * take, a.w * keep + b.w * take));
}

/** The pose of one joint with `weight` of the ragdoll over the animation. */
static MoTechPose mix_pose(const MoTechPose *animation, const MoTechPose *ragdoll, float weight) {
    if (!(weight > 0.0f)) {
        return *animation;
    }
    if (weight >= 1.0f) {
        return *ragdoll;
    }
    const MoTechVec3 step = motech_vec3_sub(ragdoll->position, animation->position);
    return (MoTechPose){.position =
                            motech_vec3_add(animation->position, motech_vec3_scale(step, weight)),
                        .rotation = mix_quat(animation->rotation, ragdoll->rotation, weight)};
}

int motech_character_blend_pose(const MoTechCharacterFrame *frame, const MoTechPose *ragdoll,
                                MoTechPose *out) {
    if (!animated_ok(frame) || !ragdoll || !out) {
        return MOTECH_ERR_INVALID;
    }
    for (uint32_t i = 0; i < frame->rig->joint_count; i++) {
        if (!pose_ok(&ragdoll[i])) {
            return MOTECH_ERR_INVALID;
        }
    }
    float strengths[MOTECH_RAGDOLL_MAX_JOINTS];
    fill_strengths(frame, strengths);
    const bool on = frame->blend->enabled == 1;
    const bool dead = frame->blend->phase == MOTECH_CHARACTER_DEAD;
    /* a living character stands where its animation says, however far its pinned ragdoll lags */
    const MoTechVec3 lag = dead
                               ? motech_vec3(0.0f, 0.0f, 0.0f)
                               : motech_vec3_sub(frame->animation[0].position, ragdoll[0].position);
    for (uint32_t i = 0; i < frame->rig->joint_count; i++) {
        const float weight = dead ? 1.0f : 1.0f - strengths[i];
        MoTechPose limb = ragdoll[i];
        limb.position = motech_vec3_add(limb.position, lag);
        out[i] = mix_pose(&frame->animation[i], &limb, on ? weight : 0.0f);
    }
    return MOTECH_OK;
}

/* ---- the vector math of the IK ---- */

/** The unit vector along v, or zero when v is too short to have a direction. */
static MoTechVec3 direction(MoTechVec3 v) {
    const float length = motech_vec3_length(v);
    if (!(length > TINY)) {
        return motech_vec3(0.0f, 0.0f, 0.0f);
    }
    return motech_vec3_scale(v, 1.0f / length);
}

/** True for a vector that direction did not give up on. */
static bool has_direction(MoTechVec3 v) {
    return motech_vec3_dot(v, v) > 0.0f;
}

/** The unit part of v at a right angle to the unit vector n, or zero. */
static MoTechVec3 across(MoTechVec3 v, MoTechVec3 n) {
    return direction(motech_vec3_sub(v, motech_vec3_scale(n, motech_vec3_dot(v, n))));
}

/** A unit vector at a right angle to the unit vector n. */
static MoTechVec3 any_across(MoTechVec3 n) {
    const MoTechVec3 side = across(motech_vec3(1.0f, 0.0f, 0.0f), n);
    return has_direction(side) ? side : across(motech_vec3(0.0f, 1.0f, 0.0f), n);
}

/** The shortest turn from the unit vector u to the unit vector v. A half turn goes around the
 * part of `axis` at a right angle to u. */
static MoTechQuat arc(MoTechVec3 u, MoTechVec3 v, MoTechVec3 axis) {
    const float cosine = motech_vec3_dot(u, v);
    if (cosine < HALF_TURN_DOT) {
        MoTechVec3 side = across(axis, u);
        side = has_direction(side) ? side : any_across(u);
        return motech_quat(side.x, side.y, side.z, 0.0f);
    }
    const MoTechVec3 turn = motech_vec3_cross(u, v);
    return motech_quat_normalize(motech_quat(turn.x, turn.y, turn.z, 1.0f + cosine));
}

/** The turn around the unit axis that brings the side of `from` to that of `to`. */
static MoTechQuat twist(MoTechVec3 from, MoTechVec3 to, MoTechVec3 axis) {
    const MoTechVec3 a = across(from, axis);
    const MoTechVec3 b = across(to, axis);
    if (!has_direction(a) || !has_direction(b)) {
        return motech_quat_identity();
    }
    return arc(a, b, axis);
}

/* ---- the chains of a figure ---- */

/** A joint in model space. */
typedef struct Joint {
    MoTechQuat rotation;
    MoTechQuat parent; /* the model rotation of the parent */
    MoTechVec3 position;
    float scale;
} Joint;

/** True when a figure has its arrays and a sound count. */
static bool figure_ok(const MoTechCharacterFigure *figure) {
    bool arrays = figure && figure->parents && figure->pose;
    return arrays && figure->joint_count > 0 && figure->joint_count <= MOTECH_SKELETON_MAX_JOINTS;
}

/** Lists a joint and its ancestors, the joint first. Returns the count or a negative status. */
static int chain_of(const MoTechCharacterFigure *figure, uint32_t joint, uint32_t *chain) {
    if (joint >= figure->joint_count) {
        return MOTECH_ERR_INVALID;
    }
    int count = 0;
    int32_t at = (int32_t)joint;
    while (at >= 0) {
        chain[count] = (uint32_t)at;
        count++;
        const int32_t parent = figure->parents[at];
        if (parent < -1 || parent >= at) {
            return MOTECH_ERR_INVALID;
        }
        at = parent;
    }
    return count;
}

/** Steps from a joint in model space to one of its children. */
static int descend(Joint *joint, const MoTechTransform *local) {
    if (!finite3(local->position) || !unit4(local->rotation) || !positive(local->scale.x)) {
        return MOTECH_ERR_INVALID;
    }
    if (local->scale.y != local->scale.x || local->scale.z != local->scale.x) {
        return MOTECH_ERR_UNSUPPORTED;
    }
    const MoTechVec3 reach = motech_vec3_scale(local->position, joint->scale);
    joint->position = motech_vec3_add(joint->position, motech_quat_rotate(joint->rotation, reach));
    joint->parent = joint->rotation;
    joint->rotation = motech_quat_normalize(motech_quat_mul(joint->rotation, local->rotation));
    joint->scale *= local->scale.x;
    return MOTECH_OK;
}

/** Finds a joint in model space. */
static int model_joint(const MoTechCharacterFigure *figure, uint32_t index, Joint *out) {
    uint32_t chain[MOTECH_SKELETON_MAX_JOINTS];
    const int count = chain_of(figure, index, chain);
    if (count < 0) {
        return count;
    }
    Joint joint = {.rotation = motech_quat_identity(),
                   .parent = motech_quat_identity(),
                   .position = motech_vec3(0.0f, 0.0f, 0.0f),
                   .scale = 1.0f};
    for (size_t left = (size_t)count; left > 0; left--) {
        const int rc = descend(&joint, &figure->pose[chain[left - 1]]);
        if (rc != MOTECH_OK) {
            return rc;
        }
    }
    *out = joint;
    return MOTECH_OK;
}

/** True when `above` is a joint between `joint` and its root. */
static bool is_ancestor(const MoTechCharacterFigure *figure, uint32_t above, uint32_t joint) {
    uint32_t chain[MOTECH_SKELETON_MAX_JOINTS];
    const int count = chain_of(figure, joint, chain);
    for (int i = 1; i < count; i++) {
        if (chain[i] == above) {
            return true;
        }
    }
    return false;
}

/** Turns a joint to a model rotation, with a weight. A weight of 0 writes nothing. */
static void turn_joint(MoTechTransform *local, MoTechQuat parent, MoTechQuat model, float weight) {
    if (!(weight > 0.0f)) {
        return;
    }
    const MoTechQuat wanted =
        motech_quat_normalize(motech_quat_mul(motech_quat_inverse(parent), model));
    local->rotation = weight >= 1.0f ? wanted : mix_quat(local->rotation, wanted, weight);
}

/* ---- two bones ---- */

/** The three joints of a chain in model space, and the two bone lengths. */
typedef struct Limb {
    Joint start, middle, end;
    float upper, lower;
} Limb;

/** True when the request is finite and in range. */
static bool two_bone_ok(const MoTechTwoBoneIk *ik) {
    bool aimed = ik && finite3(ik->target) && finite3(ik->pole);
    bool hinged = aimed && finite3(ik->middle_axis) && unit3(ik->middle_axis);
    bool softened = hinged && positive(ik->soften) && ik->soften <= 1.0f;
    return softened && weight_ok(ik->weight);
}

/** Reads the chain of a request. */
static int read_limb(const MoTechCharacterFigure *figure, const MoTechTwoBoneIk *ik, Limb *limb) {
    int rc = model_joint(figure, ik->start, &limb->start);
    if (rc == MOTECH_OK) {
        rc = model_joint(figure, ik->middle, &limb->middle);
    }
    if (rc == MOTECH_OK) {
        rc = model_joint(figure, ik->end, &limb->end);
    }
    if (rc != MOTECH_OK) {
        return rc;
    }
    if (!is_ancestor(figure, ik->start, ik->middle) || !is_ancestor(figure, ik->middle, ik->end)) {
        return MOTECH_ERR_INVALID;
    }
    limb->upper = motech_vec3_length(motech_vec3_sub(limb->middle.position, limb->start.position));
    limb->lower = motech_vec3_length(motech_vec3_sub(limb->end.position, limb->middle.position));
    return limb->upper > TINY && limb->lower > TINY ? MOTECH_OK : MOTECH_ERR_INVALID;
}

/** The distance from start to end that the chain takes for a wanted one. Near the full reach it
 * slows down and never snaps straight. */
static float reach_of(const Limb *limb, float soften, float wanted) {
    const float most = limb->upper + limb->lower;
    const float soft = most * soften;
    float reach = wanted;
    if (reach > soft) {
        const float room = most - soft;
        const float past = wanted - soft;
        reach = room > 0.0f ? soft + room * past / (past + room) : most;
    }
    const float least = fmaxf(fabsf(limb->upper - limb->lower), TINY);
    return fminf(fmaxf(reach, least), most);
}

/** The side towards which the middle joint bends, at a right angle to the unit vector n. */
static MoTechVec3 bend_side(const Limb *limb, MoTechVec3 pole, MoTechVec3 n) {
    MoTechVec3 side = across(pole, n);
    if (!has_direction(side)) {
        side = across(motech_vec3_sub(limb->middle.position, limb->start.position), n);
    }
    return has_direction(side) ? side : any_across(n);
}

/** Turns the two joints of a sound chain. Returns 1 when the end is on the target. */
static int solve_limb(const MoTechCharacterFigure *figure, const MoTechTwoBoneIk *ik,
                      const Limb *limb) {
    const MoTechVec3 root = limb->start.position;
    const MoTechVec3 to_target = motech_vec3_sub(ik->target, root);
    const float wanted = motech_vec3_length(to_target);
    MoTechVec3 n = direction(to_target);
    if (!has_direction(n)) {
        n = direction(motech_vec3_sub(limb->middle.position, root));
    }
    const float reach = reach_of(limb, ik->soften, wanted);
    const MoTechVec3 side = bend_side(limb, ik->pole, n);
    const float a = limb->upper;
    const float b = limb->lower;
    const float cosine =
        fminf(fmaxf((a * a + reach * reach - b * b) / (2.0f * a * reach), -1.0f), 1.0f);
    const float sine = sqrtf(1.0f - cosine * cosine);
    const MoTechVec3 knee = motech_vec3_add(
        root, motech_vec3_scale(
                  motech_vec3_add(motech_vec3_scale(n, cosine), motech_vec3_scale(side, sine)), a));
    const MoTechVec3 foot = motech_vec3_add(root, motech_vec3_scale(n, reach));

    /* the start turns the upper bone to the knee and the hinge to the plane of the bend */
    const MoTechVec3 upper = direction(motech_vec3_sub(limb->middle.position, root));
    const MoTechVec3 upper_new = direction(motech_vec3_sub(knee, root));
    const MoTechVec3 hinge = motech_quat_rotate(limb->middle.rotation, ik->middle_axis);
    const MoTechVec3 hinge_new = direction(motech_vec3_cross(n, side));
    const MoTechQuat swing = arc(upper, upper_new, hinge);
    const MoTechQuat first = motech_quat_normalize(
        motech_quat_mul(twist(motech_quat_rotate(swing, hinge), hinge_new, upper_new), swing));

    /* the middle then turns the lower bone to the target */
    const MoTechVec3 lower = direction(
        motech_quat_rotate(first, motech_vec3_sub(limb->end.position, limb->middle.position)));
    const MoTechQuat second = arc(lower, direction(motech_vec3_sub(foot, knee)), hinge_new);

    const MoTechQuat middle_parent = motech_quat_mul(first, limb->middle.parent);
    const MoTechQuat middle_model =
        motech_quat_mul(second, motech_quat_mul(first, limb->middle.rotation));
    turn_joint(&figure->pose[ik->start], limb->start.parent,
               motech_quat_mul(first, limb->start.rotation), ik->weight);
    turn_joint(&figure->pose[ik->middle], middle_parent, middle_model, ik->weight);
    return reach == wanted && ik->weight >= 1.0f ? 1 : 0;
}

int motech_character_blend_two_bone(const MoTechCharacterBlend *blend,
                                    const MoTechCharacterFigure *figure,
                                    const MoTechTwoBoneIk *ik) {
    if (!record_ok(blend) || !figure_ok(figure) || !two_bone_ok(ik)) {
        return MOTECH_ERR_INVALID;
    }
    if (!living(blend)) {
        return 0;
    }
    Limb limb;
    const int rc = read_limb(figure, ik, &limb);
    return rc == MOTECH_OK ? solve_limb(figure, ik, &limb) : rc;
}

int motech_character_blend_grip(const MoTechCharacterBlend *blend,
                                const MoTechCharacterFigure *figure, const MoTechTwoBoneIk *arm,
                                MoTechQuat rotation) {
    if (!unit4(rotation)) {
        return MOTECH_ERR_INVALID;
    }
    const int reached = motech_character_blend_two_bone(blend, figure, arm);
    if (reached < 0 || !living(blend)) {
        return reached;
    }
    Joint hand;
    const int rc = model_joint(figure, arm->end, &hand);
    if (rc != MOTECH_OK) {
        return rc;
    }
    turn_joint(&figure->pose[arm->end], hand.parent, rotation, arm->weight);
    return reached;
}

/* ---- aim ---- */

/** True when the request is finite and in range. */
static bool aim_ok(const MoTechAimIk *ik) {
    bool aimed = ik && finite3(ik->target) && finite3(ik->pole);
    bool faced = aimed && finite3(ik->forward) && unit3(ik->forward);
    bool raised = faced && finite3(ik->up) && unit3(ik->up);
    return raised && finite3(ik->offset) && weight_ok(ik->weight);
}

/** The point of the ray from offset along forward that lies `distance` from the joint, in joint
 * space. Returns false when the ray has no such point ahead of the offset. */
static bool aim_point(MoTechVec3 offset, MoTechVec3 forward, float distance, MoTechVec3 *out) {
    const float along = motech_vec3_dot(offset, forward);
    const float disc = along * along + distance * distance - motech_vec3_dot(offset, offset);
    if (!(disc >= 0.0f)) {
        return false;
    }
    const float t = sqrtf(disc) - along;
    if (!(t > TINY)) {
        return false;
    }
    *out = motech_vec3_add(offset, motech_vec3_scale(forward, t));
    return true;
}

int motech_character_blend_aim(const MoTechCharacterBlend *blend,
                               const MoTechCharacterFigure *figure, const MoTechAimIk *ik) {
    if (!record_ok(blend) || !figure_ok(figure) || !aim_ok(ik)) {
        return MOTECH_ERR_INVALID;
    }
    if (!living(blend)) {
        return 0;
    }
    Joint joint;
    const int rc = model_joint(figure, ik->joint, &joint);
    if (rc != MOTECH_OK) {
        return rc;
    }
    const MoTechVec3 to_target = motech_vec3_sub(ik->target, joint.position);
    const MoTechVec3 aim = direction(to_target);
    MoTechVec3 point;
    if (!has_direction(aim) || !aim_point(motech_vec3_scale(ik->offset, joint.scale), ik->forward,
                                          motech_vec3_length(to_target), &point)) {
        return 0;
    }
    const MoTechVec3 now = direction(motech_quat_rotate(joint.rotation, point));
    const MoTechVec3 up = motech_quat_rotate(joint.rotation, ik->up);
    const MoTechQuat swing = arc(now, aim, up);
    const MoTechQuat turn =
        motech_quat_mul(twist(motech_quat_rotate(swing, up), ik->pole, aim), swing);
    turn_joint(&figure->pose[ik->joint], joint.parent, motech_quat_mul(turn, joint.rotation),
               ik->weight);
    return ik->weight >= 1.0f ? 1 : 0;
}

/* ---- feet ---- */

/** True when the request and the world of a foot are sound. */
static bool foot_ok(const MoTechCharacterFoot *foot, const MoTechCharacterWorld *world) {
    bool posed = foot && two_bone_ok(&foot->leg) && pose_ok(&foot->model);
    bool raised = posed && finite3(foot->up) && unit3(foot->up);
    bool reached = raised && positive(foot->above) && positive(foot->below);
    bool placed = world && world->api && world->world;
    return reached && placed;
}

/** Casts the ray of a foot from above its animated place down to below it. */
static int cast_foot(const MoTechCharacterFoot *foot, const MoTechCharacterWorld *world,
                     MoTechVec3 place, MoTechRayHit *hit) {
    const MoTechRay ray = {.origin =
                               motech_vec3_add(place, motech_vec3_scale(foot->up, foot->above)),
                           .direction = motech_vec3_scale(foot->up, -1.0f),
                           .max_distance = foot->above + foot->below,
                           .mask = foot->mask};
    return world->api->raycast(world->world, &ray, hit);
}

/** Reaches a foot for the ground that its ray hit and tilts it with that ground. */
static int plant_foot(const MoTechCharacterFigure *figure, const MoTechCharacterFoot *foot,
                      Limb *limb, const MoTechRayHit *hit) {
    const MoTechQuat to_model = motech_quat_inverse(foot->model.rotation);
    const MoTechVec3 up = direction(motech_quat_rotate(to_model, foot->up));
    const float lift = motech_vec3_dot(motech_vec3_sub(hit->point, foot->model.position), foot->up);
    MoTechTwoBoneIk leg = foot->leg;
    leg.target = motech_vec3_add(limb->end.position, motech_vec3_scale(up, lift));
    const int reached = solve_limb(figure, &leg, limb);
    Joint ankle;
    const int rc = model_joint(figure, leg.end, &ankle);
    if (rc != MOTECH_OK) {
        return rc;
    }
    const MoTechVec3 normal = direction(motech_quat_rotate(to_model, hit->normal));
    const MoTechQuat tilt =
        has_direction(normal) ? arc(up, normal, any_across(up)) : motech_quat_identity();
    turn_joint(&figure->pose[leg.end], ankle.parent, motech_quat_mul(tilt, limb->end.rotation),
               leg.weight);
    return reached;
}

int motech_character_blend_foot(const MoTechCharacterBlend *blend,
                                const MoTechCharacterFigure *figure,
                                const MoTechCharacterFoot *foot,
                                const MoTechCharacterWorld *world) {
    if (!record_ok(blend) || !figure_ok(figure) || !foot_ok(foot, world)) {
        return MOTECH_ERR_INVALID;
    }
    if (!living(blend)) {
        return 0;
    }
    if (!world->api->raycast) {
        return MOTECH_ERR_UNSUPPORTED;
    }
    Limb limb;
    const int rc = read_limb(figure, &foot->leg, &limb);
    if (rc != MOTECH_OK) {
        return rc;
    }
    const MoTechVec3 place = motech_vec3_add(
        foot->model.position, motech_quat_rotate(foot->model.rotation, limb.end.position));
    MoTechRayHit hit;
    const int found = cast_foot(foot, world, place, &hit);
    if (found != 1) {
        return found;
    }
    return plant_foot(figure, foot, &limb, &hit);
}

/* ---- the part of the tick state ---- */

/** Reads one saved record. */
static MoTechCharacterBlend read_record(const uint8_t *bytes) {
    uint32_t words[RECORD_WORDS];
    for (size_t i = 0; i < RECORD_WORDS; i++) {
        words[i] = motech_state_get_u32(bytes + i * WORD);
    }
    MoTechCharacterBlend blend;
    memcpy(&blend, words, sizeof(blend));
    return blend;
}

/** Writes one record with the lowest byte of each word first. */
static void write_record(const MoTechCharacterBlend *blend, uint8_t *bytes) {
    uint32_t words[RECORD_WORDS];
    memcpy(words, blend, sizeof(words));
    for (size_t i = 0; i < RECORD_WORDS; i++) {
        motech_state_put_u32(bytes + i * WORD, words[i]);
    }
}

/** Saves every record of the set. */
static int save_blends(void *self, void *bytes, size_t capacity, size_t *size) {
    const MoTechCharacterSet *set = self;
    const size_t total = set->count * sizeof(MoTechCharacterBlend);
    if (total > capacity) {
        return MOTECH_ERR_FULL;
    }
    uint8_t *out = bytes;
    for (uint32_t i = 0; i < set->count; i++) {
        write_record(&set->blends[i], out + i * sizeof(MoTechCharacterBlend));
    }
    *size = total;
    return MOTECH_OK;
}

/** Restores every record, after all of them proved sound. */
static int restore_blends(void *self, const void *bytes, size_t size) {
    const MoTechCharacterSet *set = self;
    if (size != set->count * sizeof(MoTechCharacterBlend)) {
        return MOTECH_ERR_FORMAT;
    }
    const uint8_t *in = bytes;
    for (uint32_t i = 0; i < set->count; i++) {
        const MoTechCharacterBlend blend = read_record(in + i * sizeof(MoTechCharacterBlend));
        if (!record_ok(&blend)) {
            return MOTECH_ERR_FORMAT;
        }
    }
    for (uint32_t i = 0; i < set->count; i++) {
        set->blends[i] = read_record(in + i * sizeof(MoTechCharacterBlend));
    }
    return MOTECH_OK;
}

/** Digests every record in its saved form. */
static int hash_blends(void *self, uint64_t *out) {
    const MoTechCharacterSet *set = self;
    uint64_t hash = MOTECH_STATE_HASH_START;
    for (uint32_t i = 0; i < set->count; i++) {
        uint8_t bytes[sizeof(MoTechCharacterBlend)];
        write_record(&set->blends[i], bytes);
        hash = motech_state_mix(hash, bytes, sizeof(bytes));
    }
    *out = hash;
    return MOTECH_OK;
}

int motech_character_blend_state_part(MoTechCharacterSet *set, MoTechStatePart *out) {
    bool empty = !set || !out || !set->blends;
    if (empty || set->count == 0 ||
        set->count > MOTECH_STATE_PART_MAX_BYTES / sizeof(MoTechCharacterBlend)) {
        return MOTECH_ERR_INVALID;
    }
    *out = (MoTechStatePart){.name = "character_blend",
                             .self = set,
                             .max_bytes = set->count * sizeof(MoTechCharacterBlend),
                             .save = save_blends,
                             .restore = restore_blends,
                             .hash = hash_blends};
    return MOTECH_OK;
}
