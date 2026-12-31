#ifndef MOTECH_RAGDOLL_H
#define MOTECH_RAGDOLL_H

#include <stddef.h>

#include "motech/physics.h"
#include "motech/safety.h"
#include "motech/status.h"

/**
 * @module The checks of a ragdoll and of its drive, and the start of one from a running animation.
 * A Physics plugin that offers MOTECH_PHYSICS_CAP_RAGDOLL links them. The types of its table are
 * in motech/physics.h.
 */

/**
 * Checks a ragdoll description.
 * @behavior Checks the joint count, the parents, the bone names, the bodies and the joint limits.
 * @invariant A description that passes has valid parents, unique bone names and no limb above the
 * entry speed. A name used twice returns MOTECH_ERR_EXISTS and every other fault
 * MOTECH_ERR_INVALID.
 */
[[nodiscard]] int motech_ragdoll_validate(const MoTechRagdollDesc *desc);
/**
 * Checks a drive against a joint count.
 * @behavior Checks the arrays, every target, every strength, the frequency, damping and torque.
 * @invariant Returns MOTECH_ERR_INVALID on a value out of range or another joint count.
 */
[[nodiscard]] int motech_ragdoll_drive_validate(const MoTechRagdollDrive *drive,
                                                size_t joint_count);

/**
 * The last two animated poses of a body that turns into a ragdoll.
 * @behavior Gives the world pose of every bone one tick apart, and the exact rate.
 * @invariant Both arrays hold one entry for each joint.
 */
typedef struct MoTechRagdollEntry {
    const MoTechPose *previous MOTECH_COUNTED_BY(joint_count);
    const MoTechPose *current MOTECH_COUNTED_BY(joint_count);
    size_t joint_count;
    MoTechTickRate tick_rate;
    float max_spin;
} MoTechRagdollEntry;
/**
 * Starts a ragdoll from the running animation.
 * @behavior Writes the current pose into every joint body, with the velocity and the spin between
 * the two poses, limited to MOTECH_RAGDOLL_ENTRY_SPEED and to max_spin.
 * @invariant Returns MOTECH_ERR_INVALID and writes nothing on a bad argument. Equal poses give
 * equal bits on every processor.
 */
[[nodiscard]] int motech_ragdoll_enter(const MoTechRagdollEntry *entry, MoTechRagdollJoint *joints,
                                       size_t joint_count);

#endif
