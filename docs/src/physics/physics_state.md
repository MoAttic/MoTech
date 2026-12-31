<!-- motech:generated, do not edit by hand -->
[Prev](physics_parts.md) | [Up](../../Home.md) | [Next](../pointer/pointer.md)

# physics_state

A physics world as one part of the tick state. A GameMod MUST list the part of every world that a tick steps.

- Module: `physics`
- Header: `include/motech/physics_state.h`
- Source: `src/physics/physics_state.c`

## Types

- `MoTechPhysicsState`: Names the plugin table, the world and the largest saved state of its config.

## Functions

- `motech_physics_state_part`: Fills a part that goes through state_save, state_restore and state_hash of the plugin.

---

## Related

- Module: `physics`
- Uses:
  - [status](../../include/motech/status.md)
  - [state](../core/state.md)
  - [physics](physics.md)
- Used By:
  - [conformance_proof_game](../core/conformance_proof_game.md)
