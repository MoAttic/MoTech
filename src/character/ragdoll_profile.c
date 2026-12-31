#include "motech/ragdoll_profile.h"

#include "physics_math.h"

/* The grounded preset, in the units that the fields of the profile name. */
static constexpr MoTechRagdollProfile GROUNDED = {.gravity = 9.81f,
                                                  .friction = 0.8f,
                                                  .bounce = 0.05f,
                                                  .damping = 0.1f,
                                                  .spin_damping = 0.3f,
                                                  .joint_friction = 0.5f,
                                                  .drive_hertz = 4.0f,
                                                  .drive_damping_ratio = 1.0f,
                                                  .drive_max_torque = 60, /* a torque and no rate */
                                                  .death_seconds = 0.8,
                                                  .limb_seconds = 0.2};

MoTechRagdollProfile motech_ragdoll_profile_grounded(void) {
    return GROUNDED;
}

/** True for a duration that turns into ticks. A NaN fails the first test. */
static bool duration_ok(double seconds) {
    return seconds > 0.0 && seconds <= MOTECH_PHYSICS_SECONDS_MOST;
}

int motech_ragdoll_profile_validate(const MoTechRagdollProfile *profile) {
    if (!profile) {
        return MOTECH_ERR_INVALID;
    }
    const float from_zero[] = {profile->gravity,
                               profile->friction,
                               profile->bounce,
                               profile->damping,
                               profile->spin_damping,
                               profile->joint_friction,
                               profile->drive_damping_ratio};
    bool ranged = profile->bounce <= 1.0f && positive(profile->drive_hertz) &&
                  positive(profile->drive_max_torque);
    for (size_t i = 0; i < sizeof from_zero / sizeof from_zero[0]; i++) {
        ranged = ranged && not_negative(from_zero[i]);
    }
    /* The limb is the shorter one, so the upper bound of the death holds it too. */
    const bool timed = duration_ok(profile->death_seconds) && profile->limb_seconds > 0.0 &&
                       profile->limb_seconds < profile->death_seconds;
    return ranged && timed ? MOTECH_OK : MOTECH_ERR_INVALID;
}

int motech_ragdoll_profile_apply(const MoTechRagdollProfile *profile, MoTechRagdollJoint *joints,
                                 size_t joint_count) {
    const bool counted = joint_count >= 1 && joint_count <= MOTECH_RAGDOLL_MAX_JOINTS;
    if (!joints || !counted || motech_ragdoll_profile_validate(profile) != MOTECH_OK) {
        return MOTECH_ERR_INVALID;
    }
    for (MoTechRagdollJoint *joint = joints; joint < joints + joint_count; joint++) {
        joint->body.friction = profile->friction;
        joint->body.bounce = profile->bounce;
        joint->body.damping = profile->damping;
        joint->body.spin_damping = profile->spin_damping;
        if (joint->parent >= 0) {
            joint->friction_torque = profile->joint_friction;
        }
    }
    return MOTECH_OK;
}

int motech_ragdoll_profile_gravity(const MoTechRagdollProfile *profile, MoTechVec3 up,
                                   MoTechVec3 *gravity) {
    /* The length of an up that is not finite is not either, and fails the bound. */
    const bool aimed = fabsf(motech_vec3_length(up) - 1.0f) <= UNIT_TOLERANCE;
    if (!gravity || !aimed || motech_ragdoll_profile_validate(profile) != MOTECH_OK) {
        return MOTECH_ERR_INVALID;
    }
    *gravity = motech_vec3_scale(up, -profile->gravity);
    return MOTECH_OK;
}

int motech_physics_seconds_to_ticks(MoTechTickRate rate, double seconds, uint32_t *ticks) {
    if (!ticks || !motech_tick_rate_valid(rate) || !duration_ok(seconds)) {
        return MOTECH_ERR_INVALID;
    }
    /* Whole nanoseconds, so a duration such as 0.8 is exact from here on. */
    const uint64_t time = (uint64_t)(seconds * (double)MOTECH_NS_PER_SECOND + 0.5);
    uint64_t nearest = motech_tick_rate_tick_at(rate, time);
    const uint64_t since = time - motech_tick_rate_time_ns(rate, nearest);
    const uint64_t until = motech_tick_rate_time_ns(rate, nearest + 1) - time;
    if (nearest == 0 || until <= since) {
        nearest++;
    }
    *ticks = (uint32_t)nearest;
    return MOTECH_OK;
}
