<!-- motech:generated, do not edit by hand -->
[Prev](ragdoll_anatomy.md) | [Up](../../Home.md) | [Next](record.md)

# ragdoll_profile

The ragdoll profile of the Physics contract: the feel of a ragdoll in SI units and seconds, the grounded preset and the whole ticks of a duration at a rate.

- Module: `character`
- Header: `include/motech/ragdoll_profile.h`
- Source: `src/character/ragdoll_profile.c`

## Types

- `MoTechRagdollProfile`: Holds the pull of the world, the surface of every bone, the dry friction of every joint, the motors of the drive and the lengths of a death and of the struck limb going limp.

## Functions

- `motech_ragdoll_profile_grounded`: Returns gravity 9.81, friction 0.8, bounce 0.05, damping 0.1, spin damping 0.3, joint friction 0.5 N m, a 4 Hz drive of 60 N m at damping ratio 1, a death of 0.8 s and a limb of 0.2 s.
- `motech_ragdoll_profile_validate`: Returns MOTECH_OK when every field is finite and in range.
- `motech_ragdoll_profile_apply`: Writes friction, bounce and both dampings into the body of every joint and the friction torque into every joint but the root. The mass, the shape and the joint limits stay.
- `motech_ragdoll_profile_gravity`: Writes the pull of the profile against the up direction of the game.
- `motech_physics_seconds_to_ticks`: Writes the whole number of ticks nearest to the duration, the higher one of a tie, and at least 1. So a duration of a tick or more lasts the same time at every rate to within half a tick.

---

## Related

- Module: `character`
- Uses:
  - [safety](../../include/motech/safety.md)
  - [physics](../physics/physics.md)
- Used By:
  - [character_blend](../character_blend/character_blend.md)
  - [death_handoff](../character_blend/death_handoff.md)
