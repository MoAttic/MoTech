<!-- motech:generated, do not edit by hand -->
[Prev](../pause/pause.md) | [Up](../../Home.md) | [Next](physics.md)

# debris

Debris: thrown pieces as FREE bodies of any Physics plugin. A game steps the world, reads each piece with body_state and culls the ones that left the level or fell asleep. The list of piece ids is state of the game, so a game that rolls back MUST keep it in its tick state.

- Module: `physics`
- Header: `include/motech/debris.h`
- Source: `src/physics/debris.c`

## Types

- `MoTechDebrisLimits`: A piece goes when its center leaves the box from low to high, or when it sleeps and cull_resting is 1.
- `MoTechDebrisThrow`: Holds the body and the push that throws it, at a world point, or at the center of the body for a null point.

## Functions

- `motech_debris_spawn`: Creates the body, pushes it and writes its id.
- `motech_debris_cull`: Destroys every listed body that the limits end and closes the gaps of the list in order. Writes the new count.

---

## Related

- Module: `physics`
- Uses:
  - [safety](../../include/motech/safety.md)
  - [status](../../include/motech/status.md)
  - [vec3](../../include/motech/vec3.md)
  - [physics](physics.md)
- Used By: none
