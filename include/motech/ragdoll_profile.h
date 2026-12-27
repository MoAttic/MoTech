#ifndef MOTECH_RAGDOLL_PROFILE_H
#define MOTECH_RAGDOLL_PROFILE_H

#include <stddef.h>
#include <stdint.h>

#include "motech/physics.h"
#include "motech/safety.h"

/**
 * @module The ragdoll profile of the Physics contract: the feel of a ragdoll in SI units and
 * seconds, the grounded preset and the whole ticks of a duration at a rate.
 */

/* The longest duration that turns into ticks, in seconds. */
#define MOTECH_PHYSICS_SECONDS_MOST 1.0e6

/**
 * The feel of a ragdoll in SI units, free of any tick rate.
 * @behavior Holds the pull of the world, the surface of every bone, the dry friction of every
 * joint, the motors of the drive and the lengths of a death and of the struck limb going limp.
 * @invariant It holds no mass, because mass belongs to a skeleton. A game takes a preset, writes
 * the fields that differ and passes the result on. Nothing fills a field in later.
 */
typedef struct MoTechRagdollProfile {
    float gravity;             /* m/s^2, the length of the pull, along the down of the game */
    float friction;            /* Coulomb coefficient of a bone, no unit */
    float bounce;              /* restitution of a bone, 0 to 1 */
    float damping;             /* share of the velocity lost per second, 1/s */
    float spin_damping;        /* share of the spin lost per second, 1/s */
    float joint_friction;      /* dry friction torque of a joint, N m */
    float drive_hertz;         /* frequency of the joint motors, Hz */
    float drive_damping_ratio; /* 1 is critical damping */
    float drive_max_torque;    /* N m */
    double death_seconds;      /* the drive falls from full to nothing */
    double limb_seconds;       /* the same for the struck limb, shorter than a death */
} MoTechRagdollProfile;

/**
 * The grounded, weighty ragdoll preset.
 * @behavior Returns gravity 9.81, friction 0.8, bounce 0.05, damping 0.1, spin damping 0.3, joint
 * friction 0.5 N m, a 4 Hz drive of 60 N m at damping ratio 1, a death of 0.8 s and a limb of
 * 0.2 s.
 * @invariant A game asks for it by this name. No plugin and no call applies it unasked.
 */
[[nodiscard]] MoTechRagdollProfile motech_ragdoll_profile_grounded(void);
/**
 * Checks a ragdoll profile.
 * @behavior Returns MOTECH_OK when every field is finite and in range.
 * @invariant Returns MOTECH_ERR_INVALID on a null profile, a negative value, a bounce above 1, a
 * drive without frequency or torque, a duration not above 0 or above MOTECH_PHYSICS_SECONDS_MOST
 * and a limb that is not shorter than the death.
 */
[[nodiscard]] int motech_ragdoll_profile_validate(const MoTechRagdollProfile *profile);
/**
 * Gives a skeleton the surface and the joint friction of a profile.
 * @behavior Writes friction, bounce and both dampings into the body of every joint and the friction
 * torque into every joint but the root. The mass, the shape and the joint limits stay.
 * @invariant Returns MOTECH_ERR_INVALID and writes nothing on a bad profile, no joints or more than
 * MOTECH_RAGDOLL_MAX_JOINTS. A game that wants one bone to differ writes it after this call.
 */
[[nodiscard]] int motech_ragdoll_profile_apply(const MoTechRagdollProfile *profile,
                                               MoTechRagdollJoint *joints, size_t joint_count);
/**
 * The gravity of a world under a profile.
 * @behavior Writes the pull of the profile against the up direction of the game.
 * @invariant Returns MOTECH_ERR_INVALID and writes nothing on a bad profile, a null output or an up
 * that has no unit length.
 */
[[nodiscard]] int motech_ragdoll_profile_gravity(const MoTechRagdollProfile *profile, MoTechVec3 up,
                                                 MoTechVec3 *gravity);
/**
 * Turns a duration into ticks of a rate.
 * @behavior Writes the whole number of ticks nearest to the duration, the higher one of a tie, and
 * at least 1. So a duration of a tick or more lasts the same time at every rate to within half a
 * tick.
 * @invariant Returns MOTECH_ERR_INVALID and writes nothing on a rate that motech_tick_rate_valid
 * refuses, a null output or seconds not above 0 or above MOTECH_PHYSICS_SECONDS_MOST. The count
 * comes from whole nanoseconds and the two integers of the rate, equal on every processor.
 */
[[nodiscard]] int motech_physics_seconds_to_ticks(MoTechTickRate rate, double seconds,
                                                  uint32_t *ticks);

#endif
