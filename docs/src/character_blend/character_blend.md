<!-- motech:generated, do not edit by hand -->
[Prev](../character/select_exit.md) | [Up](../../Home.md) | [Next](death_handoff.md)

# character_blend

Blends the animation of a character with its ragdoll and corrects the pose of a living character with inverse kinematics. A death drives the ragdoll towards the running animation with falling strength, a hit weakens one limb for a short time, and the IK plants feet, holds what the hands carry and turns the head or the back. Everything that a tick decides is in MoTechCharacterBlend, which MUST be a part of the tick state. All results have equal bits on every processor. One tick of a game runs in this order: kill and hit for what happened, apply for every character, the physics step, then step for every character. An API that returns an int returns a negative status on failure and then changes nothing it was given, unless its comment says otherwise.

- Module: `character_blend`
- Header: `include/motech/character_blend.h`
- Source: `src/character_blend/character_blend.c`

## Types

- `MoTechCharacterPhase`: Names the two phases of a character.
- `MoTechCharacterBlend`: Holds the toggle, the phase, the ticks since death, the joint that the killing hit struck and the ticks that the flinch of each joint still lasts.
- `MoTechCharacterRig`: Lists the parent of each joint in the joint order of the ragdoll.
- `MoTechCharacterBlendConfig`: Sets the length of a death, the shorter time in which the struck limb goes limp, the length of a flinch, the strength of a limb at the start of a flinch and the motors of the drive.
- `MoTechCharacterFrame`: Names the rig, the config, the record and the world pose that the running death, hit or live animation gives each joint of the rig in this tick.
- `MoTechCharacterWorld`: Names where the ragdolls and the level meshes are.
- `MoTechCharacterRelease`: Names the bodies of the bones in the joint order of the rig, the velocity the character had, the extra velocity that the bone farthest along up gets to tip the body over, and the world up direction.
- `MoTechCharacterFigure`: Holds the parent of each joint and the pose in the joint order of the Animation contract.
- `MoTechCharacterFoot`: Names the two bone chain from hip to foot, the world place and rotation of the model of the character, the world up direction and how far above and below the foot the ray looks.
- `MoTechCharacterSet`: Views the records of all characters of a match.

## Functions

- `motech_character_blend_profile`: Writes death_ticks and death_limb_ticks from the seconds of the profile at the rate, and hertz, damping_ratio and max_torque from its drive. The flinch fields stay.
- `motech_character_blend_config_check`: Returns MOTECH_OK when every field is finite and in range.
- `motech_character_rig_check`: Returns MOTECH_OK for one root at joint 0 and parents that come before their joints.
- `motech_character_blend_init`: Writes an ALIVE record without any timer and with the given toggle.
- `motech_character_blend_enable`: Off drops every timer, so the game shows its own animation again.
- `motech_character_blend_kill`: Returns 1 and starts the death when the character lived, with the struck joint or -1 when no joint is known. A running flinch ends. The struck limb is that joint and every joint below it.
- `motech_character_blend_hit`: Returns 1 and weakens the struck joint and every joint below it. A second hit starts their flinch again. The game pushes the struck body with motech_physics_hit_impulse.
- `motech_character_blend_step`: Counts the death up and every flinch down, after the physics step of the tick.
- `motech_character_blend_active`: Returns 1 during a flinch and from a death until the tick after its last strength.
- `motech_character_blend_strengths`: In a death the strengths fall from 1 to 0 over death_ticks, and those of the struck limb over death_limb_ticks. In a flinch a struck joint starts at flinch_strength and rises to 1 over flinch_ticks. Every other joint has 1.
- `motech_character_blend_apply`: Returns 1 after it gave the ragdoll the local rotations of the animation and the strengths of this tick. While the character lives it also sets the root body to joint 0 of the animation at rest, because a drive cannot hold a root. The game enters a new ragdoll with motech_ragdoll_enter.
- `motech_character_blend_release`: Returns 1 after it moved every bone by the same step, so that joint 0 is where the frame animation puts it, and gave every bone the velocity of the release plus its own velocity relative to joint 0. A bone also gets a share of topple that grows from 0 at the lowest bone along up to all of it at the highest one, and all of it when no bone is higher than another. Every bone wakes. The game calls it once in the tick of the death, before it pushes the bones.
- `motech_character_blend_pose`: Mixes the pose of the ragdoll over the animation, more where a joint is weaker. The ragdoll of a living character is first moved so that its joint 0 lies on that of the animation, so no limb trails behind a moving character. A dead character whose layer is on takes the ragdoll pose.
- `motech_character_blend_two_bone`: Does the work of two_bone_ik of the Animation contract with equal bits and without a table of trigonometry. It turns only the start and the middle joint.
- `motech_character_blend_aim`: Does the work of aim_ik of the Animation contract with equal bits. It aims the ray from offset along forward at the target and then turns the up axis towards the pole.
- `motech_character_blend_grip`: Reaches the target of the arm like motech_character_blend_two_bone, then turns the end joint to the model space rotation of the grip with the weight of the arm.
- `motech_character_blend_foot`: Casts a ray down at the animated foot. The foot keeps its animated height above the floor, now above the ground that the ray hit, and tilts with that ground.
- `motech_character_blend_state_part`: Fills a part that saves, restores and hashes every record of the set.

---

## Related

- Module: `character_blend`
- Uses:
  - [safety](../../include/motech/safety.md)
  - [status](../../include/motech/status.md)
  - [vec3](../../include/motech/vec3.md)
  - [animation](../animation/animation.md)
  - [ragdoll_profile](../character/ragdoll_profile.md)
  - [state](../core/state.md)
  - [physics](../physics/physics.md)
- Used By: none
