#ifndef MOTECH_RAGDOLL_ANATOMY_H
#define MOTECH_RAGDOLL_ANATOMY_H

#include <stddef.h>
#include <stdint.h>

#include "motech/physics.h"

/**
 * @module The anatomy of ragdoll joints: how far each joint of a body can go, the binding of a
 * joint to it, and the check that refuses a joint which bends the wrong way. Every angle is in
 * radians and counts from the straight limb of a person who stands with hanging arms, never from
 * the pose a skeleton rests in. A game MUST call stance or name the directions itself, then bind,
 * then settle.
 */

/**
 * The joint of a body that a ragdoll joint stands for.
 * @behavior Names the joint, which fixes its kind, the way it flexes and how far it can go.
 * @invariant 0 is no anatomy, so a forgotten field is refused. `ELBOW` and `KNEE` are hinges and
 * the rest are balls. An elbow hangs on a shoulder and a knee on a hip.
 */
typedef enum MoTechAnatomy {
    MOTECH_ANATOMY_SPINE = 1,
    MOTECH_ANATOMY_NECK,
    MOTECH_ANATOMY_CLAVICLE,
    MOTECH_ANATOMY_SHOULDER,
    MOTECH_ANATOMY_ELBOW,
    MOTECH_ANATOMY_WRIST,
    MOTECH_ANATOMY_HIP,
    MOTECH_ANATOMY_KNEE,
    MOTECH_ANATOMY_ANKLE,
    MOTECH_ANATOMY_TAIL
} MoTechAnatomy;
/**
 * How far a joint of a body can go.
 * @behavior bend_back is the reach against the way the bone flexes, and bend_most the reach along
 * it. side_in is the reach towards the middle of the body and side_out away from it. twist is the
 * reach around the bone to either side.
 * @invariant No value is negative. A hinge has no side and no twist.
 */
typedef struct MoTechJointRange {
    uint32_t kind; /* MoTechJointKind */
    float bend_back;
    float bend_most;
    float side_in;
    float side_out;
    float twist;
} MoTechJointRange;

/**
 * The trunk that a limb hangs on.
 * @behavior Gives three axes of the hips for a leg and of the chest for an arm.
 * @invariant Unit vectors at right angles. out points away from the middle of the body, to the left
 * for a left limb. For a joint on the middle either side will do.
 */
typedef struct MoTechTrunk {
    MoTechVec3 out;
    MoTechVec3 up;
    MoTechVec3 front;
} MoTechTrunk;

/**
 * A joint in the pose a skeleton is bound in.
 * @behavior Gives the two bodies, the joint point, the way the bone points now and while the limb
 * is straight, the way it goes as the joint flexes and the way out from the middle of the body, all
 * in one space. motech_joint_stance writes along, bend and out from the trunk.
 * @invariant The directions are unit vectors, and bend is at right angles to along. bone goes from
 * the joint to the next one, and never to the middle of a body that lies beside its bone. For an
 * elbow and a knee along is the direction of the bone above the joint.
 */
typedef struct MoTechJointPlace {
    uint32_t anatomy; /* MoTechAnatomy */
    MoTechPose parent;
    MoTechPose child;
    MoTechVec3 pivot;
    MoTechVec3 bone;
    MoTechVec3 along;
    MoTechVec3 bend;
    MoTechVec3 out;
} MoTechJointPlace;

/**
 * The largest range of a joint.
 * @behavior Writes the kind and the reach that a body allows the joint.
 * @invariant Returns MOTECH_ERR_INVALID and writes nothing on an unknown anatomy or a null output.
 */
[[nodiscard]] int motech_joint_range(uint32_t anatomy, MoTechJointRange *range);
/**
 * Finds the directions of a joint from the trunk.
 * @behavior Writes along, bend and out of a place whose anatomy and bone are set. Below a
 * shoulder or a hip the front of the trunk goes with the parent bone, by the shortest turn from
 * where that bone hangs. An elbow flexes to the front and a knee to the back.
 * @invariant parent_bone is a unit vector from the start of the parent bone to its end, and only a
 * joint below a shoulder or a hip reads it. No direction comes from the plane of two bones, which
 * is noise in a straight limb. Returns MOTECH_ERR_INVALID and writes nothing on an unknown anatomy
 * or on directions that are no unit vectors or not at right angles.
 */
[[nodiscard]] int motech_joint_stance(const MoTechTrunk *trunk, MoTechVec3 parent_bone,
                                      MoTechJointPlace *place);
/**
 * Binds a joint to its anatomy.
 * @behavior Writes the kind, the anatomy, both frames, the bend and the largest range of the joint.
 * The bodies may be bent or raised in the pose of the binding, since the limits count from along.
 * @invariant The bone name, the parent, the body and the friction stay. Returns MOTECH_ERR_INVALID
 * and writes nothing on an unknown anatomy, a value that is not finite, a hinge along its own
 * bone or directions that are not at right angles. Plain arithmetic and square
 * roots alone, so every processor gets the same bits.
 */
[[nodiscard]] int motech_joint_bind(const MoTechJointPlace *place, MoTechRagdollJoint *joint);
/**
 * Fits a bound hinge to the pose a ragdoll starts from.
 * @behavior A limb that is clearly bent keeps the plane it bends in, up to a roll around the bone
 * above it of 75 degrees for an elbow and 40 for a knee from the bound plane. The frame of the
 * child then takes the axis of its parent, so a rolled forearm does not snap. The limits stay, and
 * a limb a little past them eases in. A ball stays as it is.
 * @invariant Fit a joint that was just bound, once for each start. A limb that is nearly straight
 * or bent backwards keeps the bound plane. Returns MOTECH_ERR_INVALID and writes nothing on a null
 * pointer or a pose that is not finite.
 */
[[nodiscard]] int motech_joint_settle(const MoTechPose *parent, const MoTechPose *child,
                                      MoTechRagdollJoint *joint);
/**
 * Checks one joint of a skeleton against its anatomy.
 * @behavior Returns MOTECH_OK when the joint can only go where a body allows it. The kind MUST be
 * that of the anatomy, the body MUST not lie behind its joint, the axis MUST flex the bone towards
 * bend, and every limit MUST hold the straight limb and stay within motech_joint_range.
 * @invariant Returns MOTECH_ERR_INVALID on a reversed or degenerate axis, on a limit that is open,
 * empty or past the range, on an elbow that hangs on no shoulder or flexes to the back, and on a
 * knee that hangs on no hip or flexes to the front. Every joint before index MUST have passed.
 */
[[nodiscard]] int motech_joint_check(const MoTechRagdollJoint *joints, size_t index);

#endif
