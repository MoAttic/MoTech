#include "motech/ragdoll_profile.h"

#include <math.h>

constexpr float UNIT_TOLERANCE = 1.0e-3f;

/* The grounded preset. SI values of the world and the material. */
constexpr float GROUNDED_GRAVITY = 9.81f;       /* m/s^2 */
constexpr float GROUNDED_FRICTION = 0.8f;       /* coefficient */
constexpr float GROUNDED_BOUNCE = 0.05f;        /* restitution */
constexpr float GROUNDED_DAMPING = 0.1f;        /* 1/s */
constexpr float GROUNDED_SPIN_DAMPING = 0.3f;   /* 1/s */
constexpr float GROUNDED_JOINT_FRICTION = 0.5f; /* N m */
constexpr float GROUNDED_DRIVE_TORQUE = 60;     /* N m, a torque and no rate */
/* Solver tuning of the joint motors. */
constexpr float GROUNDED_DRIVE_HERTZ = 4.0f;
constexpr float GROUNDED_DRIVE_RATIO = 1.0f;
/* Durations, in seconds. */
constexpr double GROUNDED_DEATH_SECONDS = 0.8;
constexpr double GROUNDED_LIMB_SECONDS = 0.2;

/** True when every component is finite. */
static bool finite3(MoTechVec3 v) {
    return isfinite(v.x) && isfinite(v.y) && isfinite(v.z);
}

/** True when a value is finite and above 0. */
static bool positive(float v) {
    return isfinite(v) && v > 0.0f;
}

/** True when a value is finite and not below 0. */
static bool not_negative(float v) {
    return isfinite(v) && v >= 0.0f;
}

MoTechRagdollProfile motech_ragdoll_profile_grounded(void) {
    return (MoTechRagdollProfile){.gravity = GROUNDED_GRAVITY,
                                  .friction = GROUNDED_FRICTION,
                                  .bounce = GROUNDED_BOUNCE,
                                  .damping = GROUNDED_DAMPING,
                                  .spin_damping = GROUNDED_SPIN_DAMPING,
                                  .joint_friction = GROUNDED_JOINT_FRICTION,
                                  .drive_hertz = GROUNDED_DRIVE_HERTZ,
                                  .drive_damping_ratio = GROUNDED_DRIVE_RATIO,
                                  .drive_max_torque = GROUNDED_DRIVE_TORQUE,
                                  .death_seconds = GROUNDED_DEATH_SECONDS,
                                  .limb_seconds = GROUNDED_LIMB_SECONDS};
}

/** True for a duration that turns into ticks. A NaN fails the first test. */
static bool duration_ok(double seconds) {
    return seconds > 0.0 && seconds <= MOTECH_PHYSICS_SECONDS_MOST;
}

/** True when the bounce, the friction and the damping of the bodies are in range. */
static bool surface_ok(const MoTechRagdollProfile *profile) {
    bool bounces = not_negative(profile->bounce) && profile->bounce <= 1.0f;
    return bounces && not_negative(profile->friction) && not_negative(profile->damping);
}

int motech_ragdoll_profile_validate(const MoTechRagdollProfile *profile) {
    if (!profile) {
        return MOTECH_ERR_INVALID;
    }
    bool pulls = not_negative(profile->gravity) && not_negative(profile->spin_damping) &&
                 not_negative(profile->joint_friction);
    bool drive = positive(profile->drive_hertz) && not_negative(profile->drive_damping_ratio) &&
                 positive(profile->drive_max_torque);
    bool lasting = duration_ok(profile->death_seconds) && duration_ok(profile->limb_seconds);
    bool timed = lasting && profile->limb_seconds < profile->death_seconds;
    bool shaped = pulls && drive && surface_ok(profile);
    return shaped && timed ? MOTECH_OK : MOTECH_ERR_INVALID;
}

int motech_ragdoll_profile_apply(const MoTechRagdollProfile *profile, MoTechRagdollJoint *joints,
                                 size_t joint_count) {
    bool sized = joints && joint_count >= 1 && joint_count <= MOTECH_RAGDOLL_MAX_JOINTS;
    if (!sized || motech_ragdoll_profile_validate(profile) != MOTECH_OK) {
        return MOTECH_ERR_INVALID;
    }
    for (size_t i = 0; i < joint_count; i++) {
        MoTechBodyDesc *body = &joints[i].body;
        body->friction = profile->friction;
        body->bounce = profile->bounce;
        body->damping = profile->damping;
        body->spin_damping = profile->spin_damping;
        if (joints[i].parent >= 0) {
            joints[i].friction_torque = profile->joint_friction;
        }
    }
    return MOTECH_OK;
}

int motech_ragdoll_profile_gravity(const MoTechRagdollProfile *profile, MoTechVec3 up,
                                   MoTechVec3 *gravity) {
    bool aimed = finite3(up) && fabsf(motech_vec3_length(up) - 1.0f) <= UNIT_TOLERANCE;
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
    /* whole nanoseconds, so a duration such as 0.8 is exact from here on */
    uint64_t time = (uint64_t)(seconds * (double)MOTECH_NS_PER_SECOND + 0.5);
    uint64_t below = motech_tick_rate_tick_at(rate, time);
    uint64_t short_by = time - motech_tick_rate_time_ns(rate, below);
    uint64_t over_by = motech_tick_rate_time_ns(rate, below + 1) - time;
    uint64_t nearest = over_by <= short_by ? below + 1 : below;
    *ticks = nearest > 0 ? (uint32_t)nearest : 1;
    return MOTECH_OK;
}
