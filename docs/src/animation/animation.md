<!-- motech:generated, do not edit by hand -->
[Prev](../../include/motech/workers.md) | [Up](../../Home.md) | [Next](../audio/audio.md)

# animation

The Animation plugin contract: skeletons, clips, layered blending, model matrices and inverse kinematics over plain pose arrays. A game samples at the time of a tick for the match and at the time of the picture for the eye. A pose array MUST hold one entry for each joint of its skeleton. The cursors and the pose of a match are a part of its tick state.

- Module: `animation`
- Header: `include/motech/animation.h`
- Source: `src/animation/animation.c`

## Types

- `MoTechTransform`: Holds a position, a rotation and a scale for each axis.
- `MoTechSkeletonJoint`: Names the joint, its parent and its place at rest.
- `MoTechSkeletonDesc`: Holds the joints and their count.
- `MoTechVec3Key`: Holds a value at a time in seconds from the start of the clip.
- `MoTechQuatKey`: Holds a unit rotation at a time in seconds from the start of the clip.
- `MoTechClipTrack`: Holds the position, rotation and scale keys. A list without keys keeps the rest value.
- `MoTechClipDesc`: Holds the skeleton, the length in seconds and one track for each joint.
- `MoTechBlendLayer`: Gives a pose, its weight and an optional weight for each joint. An additive layer adds its difference from the rest pose on top of the blended layers.
- `MoTechTwoBoneIk`: Names the start, middle and end joint, the target and the pole in model space, and the weight. The axis is the one that the middle joint bends around in its own space.
- `MoTechAimIk`: Names the joint, and the target and the pole in model space. The forward axis, the up axis and the start point of the aim are in the space of the joint.
- `MoTechAnimationCaps`: `EQUAL_BITS` gives equal bits on every processor for sample, blend and model_matrices, so a pose can start a ragdoll of the saved match. `IK` adds the two solvers.
- `MoTechAnimationApi`: sample writes the local pose of a clip at a time from 0 to its length. blend writes the weighted mix of layers over the rest pose. model_matrices writes one column major 4x4 matrix for each joint. two_bone_ik and aim_ik correct a local pose in place and return 1 when the target was reached. They return 0 when it was out of reach or the weight is below 1.
- `MoTechClipCursor`: Names the clip, its time, its weight and whether it is an additive layer.
- `MoTechAnimationState`: Views the cursors and the pose that the last tick sampled from them.

## Functions

- `motech_animation_api_check`: Returns MOTECH_OK when the size prefix, the capabilities and every slot are right.
- `motech_skeleton_validate`: Checks the joint count, the parents, the names and the rest places.
- `motech_clip_validate`: Checks the length, the track count and that the keys of each track rise in time.
- `motech_blend_validate`: Checks the layer count, every pose pointer and every weight.
- `motech_transforms_valid`: Returns true when every place is finite and every rotation has unit length.
- `motech_animation_state_part`: Fills a part that saves, restores and hashes every cursor and every joint.

---

## Related

- Module: `animation`
- Uses:
  - [safety](../../include/motech/safety.md)
  - [status](../../include/motech/status.md)
  - [vec3](../../include/motech/vec3.md)
  - [plugin](../core/plugin.md)
  - [state](../core/state.md)
- Used By:
  - [character_blend](../character_blend/character_blend.md)
  - [conformance](../core/conformance.md)
  - [conformance_proof](../core/conformance_proof.md)
