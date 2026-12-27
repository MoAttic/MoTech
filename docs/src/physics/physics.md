<!-- motech:generated, do not edit by hand -->
[Prev](gib.md) | [Up](../../Home.md) | [Next](physics_state.md)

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
- `MoTechRagdollJoint`: Names a bone, its parent, its body and the joint that ties it to the parent. The frames give the joint in the space of each body. Their x axis is the twist or hinge axis.
- `MoTechRagdollDesc`: Holds the joints of the skeleton and their count.
- `MoTechRagdollDrive`: Gives each bone its wanted rotation in the space of its parent and a strength from 0 to 1 that scales the torque. A strength of 0 leaves the joint limp.
- `MoTechPhysicsConfig`: Sets the gravity, the exact rate, the limits of bodies, speeds and state size, and when a body falls asleep.
- `MoTechPhysicsCaps`: SAVE_STATE saves and restores a world. EQUAL_BITS gives equal bits on every processor. POSE_DRIVE pulls ragdolls towards a pose. LEVEL_MESH simulates level meshes.
- `MoTechPhysicsWorld`: Holds bodies, ragdolls and meshes that never touch those of another world.
- `MoTechPhysicsApi`: step runs one tick of the configured rate. body_move brings a `MOVED` body to a pose during the next step. body_impulse pushes at a world point, or at the center for a null point. raycast and overlap return 1 on a hit and 0 on a miss. ragdoll_pose writes the world pose of every bone. state_save writes the bodies with their mask and matter, the joints, the drives, the contacts and what it takes to build them again. state_restore removes what did not exist then and brings back what did, under the same ids. state_hash digests all of it but the contacts.
- `MoTechRagdollEntry`: Gives the world pose of every bone one tick apart, and the exact rate.
- `MoTechRagdollProfile`: Holds the pull of the world, the surface of every bone, the dry friction of every joint, the motors of the drive and the lengths of a death and of the struck limb going limp.
- `MoTechBlast`: The push falls evenly from impulse at the center to nothing at radius. lift adds that share of it along up, so a body leaves the ground. max_impulse limits the whole push.

## Functions

- `motech_physics_api_check`: Returns MOTECH_OK when the size prefix, the capabilities and every slot are right.
- `motech_physics_config_check`: Returns MOTECH_OK when every field is finite and in range.
- `motech_body_validate`: Checks the shape, the motion, the size, the start state, the mass and the surface.
- `motech_level_mesh_validate`: Checks the arrays, the counts, every index and every corner.
- `motech_ragdoll_validate`: Checks the joint count, the parents, the bone names, the bodies and the joint limits.
- `motech_ragdoll_drive_validate`: Checks the arrays, every target, every strength, the frequency, damping and torque.
- `motech_ragdoll_enter`: Writes the current pose into every joint body, with the velocity and the spin between the two poses, limited to MOTECH_RAGDOLL_ENTRY_SPEED and to max_spin.
- `motech_ragdoll_profile_grounded`: Returns gravity 9.81, friction 0.8, bounce 0.05, damping 0.1, spin damping 0.3, joint friction 0.5 N m, a 4 Hz drive of 60 N m at damping ratio 1, a death of 0.8 s and a limb of 0.2 s.
- `motech_ragdoll_profile_validate`: Returns MOTECH_OK when every field is finite and in range.
- `motech_ragdoll_profile_apply`: Writes friction, bounce and both dampings into the body of every joint and the friction torque into every joint but the root. The mass, the shape and the joint limits stay.
- `motech_ragdoll_profile_gravity`: Writes the pull of the profile against the up direction of the game.
- `motech_physics_seconds_to_ticks`: Writes the whole number of ticks nearest to the duration, the higher one of a tie, and at least 1. So a duration of a tick or more lasts the same time at every rate to within half a tick.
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
- Used By:
  - [character_blend](../character_blend/character_blend.md)
  - [conformance](../core/conformance.md)
  - [conformance_proof](../core/conformance_proof.md)
  - [decal](../decal/decal.md)
  - [gib](gib.md)
  - [physics_state](physics_state.md)
