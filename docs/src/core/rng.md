<!-- motech:generated, do not edit by hand -->
[Prev](plugin.md) | [Up](../../Home.md) | [Next](../cursor/cursor.md)

# rng

Deterministic random numbers: the seed contract shared by the engine and its games. The header builds as C23 and as C++17.

- Module: `core`
- Header: `include/motech/rng.h`
- Source: `src/core/rng.c`

## Types

- `MoTechRngStream`: Separates gameplay draws from cosmetic and menu demo draws, so a draw made per rendered frame never shifts a gameplay result.
- `MoTechRng`: Holds the whole state of a SplitMix64 sequence.

## Functions

- `motech_rng_seed`: Sets the state from the seed and the stream. A null generator is ignored.
- `motech_rng_snapshot`: Returns the whole state of the generator.
- `motech_rng_restore`: The next draws repeat those that followed the snapshot. A null generator is ignored.
- `motech_rng_next_u32`: Advances the generator and returns the next value.
- `motech_rng_range_u32`: Writes a value from min up to, not including, end.
- `motech_rng_unit_f32`: Advances the generator and returns a value from 0 up to, not including, 1.
- `motech_rng_parse_seed`: Accepts decimal digits only, so no sign, space or suffix, from 0 to 2^64 - 1.

---

## Related

- Module: `core`
- Uses: [status](../../include/motech/status.md)
- Used By: [conformance_rng](conformance_rng.md), [engine](engine.md)
