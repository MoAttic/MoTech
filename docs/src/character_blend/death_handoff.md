<!-- motech:generated, do not edit by hand -->
[Prev](character_blend.md) | [Up](../../Home.md) | [Next](../core/config.md)

# death_handoff

The handoff of a body from its death clip to its ragdoll: the release mark that a game gives a clip, the time of the handoff and what poses the body in each tick of a death. Up to its mark the body follows its clip, on the ground and through the air. A clip is a number of the game. The marks are content and no part of the tick state. An API that returns an int returns a negative status on failure and then writes nothing.

- Module: `character_blend`
- Header: `include/motech/death_handoff.h`
- Source: `src/character_blend/death_handoff.c`

## Types

- `MoTechDeathMark`: Names a clip and the seconds after the death at which the body leaves it.
- `MoTechDeathProfile`: Lists the clips that have a mark. A clip that is not listed has none.
- `MoTechDeathStage`: Names the three stages of a death in their order.

## Functions

- `motech_death_profile_check`: Returns MOTECH_OK for a profile that holds to its invariant.
- `motech_death_release_seconds`: Writes the mark of the clip, or MOTECH_DEATH_RELEASE_SECONDS when it has none.
- `motech_death_release_ticks`: Writes 0 for a mark of 0 seconds. Any other time gives the ticks of motech_physics_seconds_to_ticks, at least 1.
- `motech_death_stage`: Writes MOTECH_DEATH_CLIP below the ticks of motech_death_release_ticks: the body stands where its clip has it, on the ground or in the air. Writes MOTECH_DEATH_RELEASE at that count: the game calls motech_ragdoll_enter with the poses of the clip in the tick before and in this one, so the ragdoll starts at the place and with the speed of the clip. Writes MOTECH_DEATH_RAGDOLL above it.

---

## Related

- Module: `character_blend`
- Uses:
  - [safety](../../include/motech/safety.md)
  - [status](../../include/motech/status.md)
  - [ragdoll_profile](../character/ragdoll_profile.md)
  - [step](../core/step.md)
- Used By: none
