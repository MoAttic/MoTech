#include "motech/ragdoll.h"

#include <string.h>

#include "motech/ragdoll_anatomy.h"
#include "physics_math.h"

/* ---- the description ---- */

/** Checks the name of a bone against its length and every earlier name. */
static int name_check(const MoTechRagdollJoint *joints, size_t index) {
    const char *bone = joints[index].bone;
    const size_t length = bone ? strlen(bone) : 0;
    if (length == 0 || length >= MOTECH_RAGDOLL_BONE_BYTES) {
        return MOTECH_ERR_INVALID;
    }
    for (size_t i = 0; i < index; i++) {
        if (strcmp(joints[i].bone, bone) == 0) {
            return MOTECH_ERR_EXISTS;
        }
    }
    return MOTECH_OK;
}

/** True for the single root, listed first, and for a bone tied the way its anatomy allows. */
static bool tie_ok(const MoTechRagdollJoint *joints, size_t index) {
    if (index == 0) {
        return joints[0].parent == -1;
    }
    return not_negative(joints[index].friction_torque) &&
           motech_joint_check(joints, index) == MOTECH_OK;
}

/** True when the body of a bone is one free shape and starts within the entry speed. */
static bool limb_ok(const MoTechBodyDesc *body) {
    const bool single =
        motech_body_validate(body) == MOTECH_OK && body->shape != MOTECH_SHAPE_COMPOUND;
    return single && body->motion == MOTECH_MOTION_FREE &&
           motech_vec3_length(body->velocity) <= MOTECH_RAGDOLL_ENTRY_SPEED + UNIT_TOLERANCE;
}

int motech_ragdoll_validate(const MoTechRagdollDesc *desc) {
    if (!desc || !desc->joints) {
        return MOTECH_ERR_INVALID;
    }
    if (desc->joint_count == 0 || desc->joint_count > MOTECH_RAGDOLL_MAX_JOINTS) {
        return MOTECH_ERR_INVALID;
    }
    for (size_t i = 0; i < desc->joint_count; i++) {
        const int named = name_check(desc->joints, i);
        if (named != MOTECH_OK) {
            return named;
        }
        if (!tie_ok(desc->joints, i) || !limb_ok(&desc->joints[i].body)) {
            return MOTECH_ERR_INVALID;
        }
    }
    return MOTECH_OK;
}

/* ---- the drive ---- */

int motech_ragdoll_drive_validate(const MoTechRagdollDrive *drive, size_t joint_count) {
    if (!drive || !drive->targets || !drive->strengths) {
        return MOTECH_ERR_INVALID;
    }
    const bool tuned =
        positive(drive->hertz) && not_negative(drive->damping_ratio) && positive(drive->max_torque);
    bool sound = tuned && drive->joint_count == joint_count;
    for (size_t i = 0; sound && i < joint_count; i++) {
        const float strength = drive->strengths[i];
        sound = unit4(drive->targets[i]) && strength >= 0.0f && strength <= 1.0f;
    }
    return sound ? MOTECH_OK : MOTECH_ERR_INVALID;
}

/* ---- the start from an animation ---- */

/** The velocity from one position to the next, limited to the entry speed of a ragdoll. */
static MoTechVec3 entry_velocity(MoTechVec3 from, MoTechVec3 to, float per_second) {
    const MoTechVec3 velocity = motech_vec3_scale(motech_vec3_sub(to, from), per_second);
    if (finite3(velocity)) {
        return limited(velocity, MOTECH_RAGDOLL_ENTRY_SPEED);
    }
    /* far beyond the limit, so only the direction counts, taken from halves that cannot overflow */
    const MoTechVec3 half =
        motech_vec3_sub(motech_vec3_scale(to, 0.5f), motech_vec3_scale(from, 0.5f));
    return motech_vec3_scale(direction_of(half), MOTECH_RAGDOLL_ENTRY_SPEED);
}

/** The spin that turns one rotation into another within one tick. The sine of the half angle
 * stands in for the half angle, so no processor rounds it in its own way. */
static MoTechVec3 entry_spin(MoTechQuat from, MoTechQuat to, float per_second) {
    const MoTechQuat turn = motech_quat_mul(to, motech_quat_inverse(from));
    const float shorter_way = turn.w < 0.0f ? -2.0f : 2.0f;
    return motech_vec3_scale(motech_vec3(turn.x, turn.y, turn.z), shorter_way * per_second);
}

/** True when an entry has both poses of this many joints, each of them sound, and a rate. */
static bool entry_ok(const MoTechRagdollEntry *entry, size_t joint_count) {
    if (!entry || !entry->previous || !entry->current) {
        return false;
    }
    const bool counted = joint_count > 0 && entry->joint_count == joint_count;
    bool sound = counted && motech_tick_rate_valid(entry->tick_rate) && positive(entry->max_spin);
    for (size_t i = 0; sound && i < joint_count; i++) {
        sound = pose_ok(&entry->previous[i]) && pose_ok(&entry->current[i]);
    }
    return sound;
}

int motech_ragdoll_enter(const MoTechRagdollEntry *entry, MoTechRagdollJoint *joints,
                         size_t joint_count) {
    if (!joints || !entry_ok(entry, joint_count)) {
        return MOTECH_ERR_INVALID;
    }
    const float per_second = (float)motech_tick_rate_hz(entry->tick_rate);
    for (size_t i = 0; i < joint_count; i++) {
        const MoTechPose from = entry->previous[i];
        const MoTechPose to = entry->current[i];
        const MoTechVec3 spin = entry_spin(from.rotation, to.rotation, per_second);
        MoTechBodyDesc *body = &joints[i].body;
        body->position = to.position;
        body->rotation = to.rotation;
        body->velocity = entry_velocity(from.position, to.position, per_second);
        body->spin = limited(spin, entry->max_spin);
    }
    return MOTECH_OK;
}
