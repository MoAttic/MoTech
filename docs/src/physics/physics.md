<!-- motech:generated, do not edit by hand -->
[Prev](debris.md) | [Up](../../Home.md) | [Next](physics_state.md)

# physics

The Physics plugin contract: worlds of rigid bodies, level meshes, raycasts, driven ragdolls and a saved state for rollback. A game steps a world once in each fixed tick, after its own logic, and draws between the last two poses. A title MUST set every field of a body and of the world config, because none has a default.

- Module: `physics`
- Header: `include/motech/physics.h`
- Source: `src/physics/physics.c`

## Types

- `MoTechShape`: Names the shapes a body can take.
- `MoTechMotion`: `FIXED` never moves, `MOVED` follows body_move and pushes others, and `FREE` obeys forces.
- `MoTechBodyDesc`: Holds the shape, the motion, the start state, the surface and the collision bits.
- `MoTechBodyState`: Reports the pose, the velocity, the spin and whether the body sleeps.
- `MoTechBodyMatter`: Holds the mass and the surface values of a body, with the meaning of MoTechBodyDesc.
- `MoTechRay`: Starts at the origin and reaches max_distance along a unit direction.
- `MoTechRayHit`: Names the body hit, its ragdoll and joint, the level surface, the distance, the point and the outward normal.
- `MoTechOverlap`: Names the deepest `FIXED` or `MOVED` body, the depth and the unit way out.
- `MoTechLevelMesh`: Lists the corners, three indices and one surface number for each triangle.
- `MoTechJointKind`: `BALL` swings in a cone and twists. `HINGE` turns around one axis.
- `MoTechRagdollJoint`: Names a bone, its parent and its body. motech_joint_bind writes the joint. Its frames agree in a straight limb: bone, flexion and side of a ball, axis, bone and flexion of a hinge.
- `MoTechRagdollDesc`: Holds the joints of the skeleton, at most MOTECH_RAGDOLL_MAX_JOINTS.
- `MoTechRagdollDrive`: Gives each bone its wanted rotation in the space of its parent and a strength from 0 to 1 that scales the torque. A strength of 0 leaves the joint limp.
- `MoTechPhysicsConfig`: Sets the gravity, the exact rate, the limits of bodies, speeds and state size, and when a body falls asleep.
- `MoTechPhysicsCaps`: SAVE_STATE saves and restores a world. EQUAL_BITS gives equal bits on every processor. POSE_DRIVE poses ragdolls. LEVEL_MESH simulates level meshes. OWN_CONTACTS stops own bones.
- `MoTechPhysicsWorld`: Holds bodies, ragdolls and meshes that never touch those of another world.
- `MoTechPhysicsApi`: step runs one tick of the configured rate. body_move brings a `MOVED` body to a pose during the next step. body_impulse pushes at a world point, or at the center for a null point. raycast and overlap return 1 on a hit and 0 on a miss. ragdoll_pose writes the world pose of every bone. state_save writes the bodies with their mask and matter, the joints, the drives, the contacts and what it takes to build them again. state_restore removes what did not exist then and brings back what did, under the same ids. state_hash digests all of it but the contacts.
- `MoTechRagdollEntry`: Gives the world pose of every bone one tick apart, and the exact rate.
- `MoTechBlast`: The push falls evenly from impulse at the center to nothing at radius. lift adds that share of it along up, so a body leaves the ground. max_impulse limits the whole push.

## Functions

- `motech_physics_api_check`: Returns MOTECH_OK when the size prefix, the capabilities and every slot are right.
- `motech_physics_config_check`: Returns MOTECH_OK when every field is finite and in range.
- `motech_body_validate`: Checks the shape, the motion, the size, the start state, the mass and the surface.
- `motech_level_mesh_validate`: Checks the arrays, the counts, every index and every corner.
- `motech_ragdoll_validate`: Checks the joint count, the parents, the bone names, the bodies and the joint limits.
- `motech_ragdoll_drive_validate`: Checks the arrays, every target, every strength, the frequency, damping and torque.
- `motech_ragdoll_enter`: Writes the current pose into every joint body, with the velocity and the spin between the two poses, limited to MOTECH_RAGDOLL_ENTRY_SPEED and to max_spin.
- `motech_physics_hit_impulse`: Applies `magnitude` along the ray at the hit point. Returns 1 on a hit, 0 on a miss or a negative status.
- `motech_physics_blast_impulse`: Pushes the center of each body away from the blast, or along up when it lies on the center. Returns how many the blast reached, or a negative status.

---

## Related

- Module: `physics`
- Uses:
  - [safety](../../include/motech/safety.md)
  - [status](../../include/motech/status.md)
  - [vec3](../../include/motech/vec3.md)
  - [plugin](../core/plugin.md)
  - [ragdoll_anatomy](ragdoll_anatomy.md)
- Used By:
  - [character_blend](../character_blend/character_blend.md)
  - [conformance](../core/conformance.md)
  - [conformance_proof](../core/conformance_proof.md)
  - [decal](../decal/decal.md)
  - [character_doll](../pack/character_doll.md)
  - [debris](debris.md)
  - [physics_state](physics_state.md)
  - [ragdoll_anatomy](ragdoll_anatomy.md)
  - [ragdoll_profile](ragdoll_profile.md)
