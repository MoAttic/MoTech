<!-- motech:generated, do not edit by hand -->
[Prev](profiler.md) | [Up](../../Home.md) | [Next](shared_random.md)

# rng

Deterministic random numbers: one generator, its keys and the distribution helpers that every layer shares. The simulation MUST draw through motech/shared_random.h. A client or UI module keeps a MoTechRng of its own and never saves it with the match.

- Module: `rng`
- Header: `include/motech/rng.h`
- Source: `src/core/rng.c`

## Types

- `MoTechRng`: Holds the whole state of a SplitMix64 sequence in 8 bytes.

## Functions

- `motech_rng_key`: Returns the 64 bit FNV-1a hash of the bytes of the label, without its terminator.
- `motech_rng_seed`: Sets the state to mix(mix(seed) + key), where mix is the SplitMix64 finalizer.
- `motech_rng_next_u32`: Advances the generator by one step and returns the high 32 bits of its mixed state.
- `motech_rng_range_u32`: Writes a value from min up to, not including, end. A draw that would bias the result is rejected and drawn again.
- `motech_rng_chance`: Writes true with odds of exactly numerator in denominator: the range draw from 0 to denominator is below numerator. Certain and impossible odds draw too, so the odds never decide how far the generator moves.
- `motech_rng_unit_f32`: Returns the high 24 bits of one draw times 2^-24: from 0 up to, not including, 1.
- `motech_rng_range_f32`: Writes min + unit * (end - min), from min up to, not including, end. A result that rounds up to end is rejected and drawn again.
- `motech_rng_centered_f32`: Returns unit * 2 - 1: from -1 up to, not including, 1.
- `motech_rng_triangular_f32`: Draws a, then b, as motech_rng_range_f32 does, and writes their mean as a + (b - a) * 0.5.
- `motech_rng_weighted_u32`: Draws one range value from 0 to the sum of the weights and writes the first index whose running sum exceeds it. An index with weight 0 is never picked.
- `motech_rng_parse_seed`: Accepts decimal digits only, so no sign, space or suffix, from 0 to 2^64 - 1.

---

## Related

- Module: `rng`
- Uses:
  - [safety](../../include/motech/safety.md)
  - [status](../../include/motech/status.md)
- Used By:
  - [music_catalog](../audio/music_catalog.md)
  - [conformance_rng](conformance_rng.md)
  - [engine](engine.md)
  - [shared_random](shared_random.md)
  - [loopback](../net/loopback.md)
