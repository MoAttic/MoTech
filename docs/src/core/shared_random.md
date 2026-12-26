<!-- motech:generated, do not edit by hand -->
[Prev](rng.md) | [Up](../../Home.md) | [Next](state.md)

# shared_random

The Shared layer of the random numbers: everything the simulation decides. One record lives inside the simulation state and travels with every snapshot. Client, UI and renderer code MUST NOT include this header.

- Module: `rng`
- Header: `include/motech/shared_random.h`
- Source: `src/core/shared_random.c`

## Types

- `MoTechSharedRandom`: Holds the match seed, the step counter and the authority stream.

## Functions

- `motech_shared_random_start`: Stores the seed, sets the step to 0 and seeds the authority stream with the key of MOTECH_SHARED_RANDOM_AUTHORITY_LABEL.
- `motech_shared_random_advance`: Adds 1 to the step.
- `motech_shared_random_keyed`: Seeds a generator with the match seed and the step. It then seeds the result with the state of that generator and the key (entity << 32) | tag.
- `motech_shared_random_authority`: Returns a pointer to the authority stream inside the record, so every draw from it lands in the next snapshot.
- `motech_shared_random_write`: Writes MOTECH_SHARED_RANDOM_BYTES bytes: the seed, the step and the authority state, each as 8 bytes with the lowest byte first.
- `motech_shared_random_read`: Restores the seed, the step and the authority stream, so every later draw repeats those that followed the write.
- `motech_shared_random_state_part`: Fills a part that saves, restores and hashes the canonical bytes of the record.

---

## Related

- Module: `rng`
- Uses:
  - [safety](../../include/motech/safety.md)
  - [status](../../include/motech/status.md)
  - [rng](rng.md)
  - [state](state.md)
- Used By:
  - [conformance_proof_game](conformance_proof_game.md)
  - [conformance_rng](conformance_rng.md)
  - [gamemode](gamemode.md)
  - [rollback](../rollback/rollback.md)
