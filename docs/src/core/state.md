<!-- motech:generated, do not edit by hand -->
[Prev](shared_random.md) | [Up](../../Home.md) | [Next](step.md)

# state

The tick state: named parts behind one save, one restore and one hash. The engine, the GameMod and the rollback ring all use these functions. Everything that a tick reads or writes MUST belong to a part, or a rollback gives another result.

- Module: `contracts`
- Header: `include/motech/state.h`
- Source: `src/core/state.c`

## Types

- `MoTechStatePart`: save writes the part and its size. restore brings the part back to those bytes. hash digests everything that a later tick reads.
- `MoTechStateSet`: Lists the parts in the order in which they are saved, restored and hashed.
- `MoTechStateHash`: Holds the digest of each part in the order of the set, and one over all of them.

## Functions

- `motech_state_check`: Returns MOTECH_OK when every part has a unique name, a size and all callbacks.
- `motech_state_bytes`: Returns the size of the header, of the table and of the largest save of every part.
- `motech_state_save`: Writes a table with the name and the size of each part, then the parts, and the size of the whole block.
- `motech_state_restore`: Checks the whole table against the set, then restores the parts in order.
- `motech_state_hash`: Writes the digest of each part and the digest of all.
- `motech_state_diverged`: Returns the index of the first part whose digests differ.
- `motech_state_mix`: Returns the FNV-1a hash that continues `hash` over the bytes.
- `motech_state_put_u32`: Writes 4 bytes with the lowest byte first.
- `motech_state_get_u32`: Reverses motech_state_put_u32.
- `motech_state_put_u64`: Writes 8 bytes with the lowest byte first.
- `motech_state_get_u64`: Reverses motech_state_put_u64.

---

## Related

- Module: `contracts`
- Uses:
  - [safety](../../include/motech/safety.md)
  - [status](../../include/motech/status.md)
- Used By:
  - [sim](../../include/motech/sim.md)
  - [animation](../animation/animation.md)
  - [character_blend](../character_blend/character_blend.md)
  - [conformance_bodies](conformance_bodies.md)
  - [conformance_proof](conformance_proof.md)
  - [engine](engine.md)
  - [gamemode_state](gamemode_state.md)
  - [shared_random](shared_random.md)
  - [tick](tick.md)
  - [input](../input/input.md)
  - [nav](../nav/nav.md)
  - [physics_state](../physics/physics_state.md)
