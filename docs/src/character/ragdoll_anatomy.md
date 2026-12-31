<!-- motech:generated, do not edit by hand -->
[Prev](ragdoll.md) | [Up](../../Home.md) | [Next](ragdoll_profile.md)

# ragdoll_anatomy

The anatomy of ragdoll joints: how far each joint of a body can go, the binding of a joint to it, and the check that refuses a joint which bends the wrong way. Every angle is in radians and counts from the straight limb of a person who stands with hanging arms, never from the pose a skeleton rests in. A game MUST call stance or name the directions itself, then bind, then settle.

- Module: `character`
- Header: `include/motech/ragdoll_anatomy.h`
- Source: `src/character/ragdoll_anatomy.c`

## Types

- `MoTechAnatomy`: Names the joint, which fixes its kind, the way it flexes and how far it can go.
- `MoTechJointRange`: bend_back is the reach against the way the bone flexes, and bend_most the reach along it. side_in is the reach towards the middle of the body and side_out away from it. twist is the reach around the bone to either side.
- `MoTechTrunk`: Gives three axes of the hips for a leg and of the chest for an arm.
- `MoTechJointPlace`: Gives the two bodies, the joint point, the way the bone points now and while the limb is straight, the way it goes as the joint flexes and the way out from the middle of the body, all in one space. motech_joint_stance writes along, bend and out from the trunk.

## Functions

- `motech_joint_range`: Writes the kind and the reach that a body allows the joint.
- `motech_joint_stance`: Writes along, bend and out of a place whose anatomy and bone are set. Below a shoulder or a hip the front of the trunk goes with the parent bone, by the shortest turn from where that bone hangs. An elbow flexes to the front and a knee to the back.
- `motech_joint_bind`: Writes the kind, the anatomy, both frames, the bend and the largest range of the joint. The bodies may be bent or raised in the pose of the binding, since the limits count from along.
- `motech_joint_settle`: A limb that is clearly bent keeps the plane it bends in, up to a roll around the bone above it of 75 degrees for an elbow and 40 for a knee from the bound plane. The frame of the child then takes the axis of its parent, so a rolled forearm does not snap. The limits stay, and a limb a little past them eases in. A ball stays as it is.
- `motech_joint_check`: Returns MOTECH_OK when the joint can only go where a body allows it. The kind MUST be that of the anatomy, the body MUST not lie behind its joint, the axis MUST flex the bone towards bend, and every limit MUST hold the straight limb and stay within motech_joint_range.

---

## Related

- Module: `character`
- Uses:
  - [physics](../physics/physics.md)
- Used By:
  - [character_doll](character_doll.md)
  - [ragdoll](ragdoll.md)
  - [conformance_physics](../core/conformance_physics.md)
  - [conformance_proof_game](../core/conformance_proof_game.md)
