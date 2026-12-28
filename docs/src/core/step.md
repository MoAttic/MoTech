<!-- motech:generated, do not edit by hand -->
[Prev](state.md) | [Up](../../Home.md) | [Next](text.md)

# step

The fixed step clock: frame time goes in, whole ticks of an exact rate come out and the rest is the interpolation alpha. The engine loop runs on it. Tick boundaries MUST come from the two integers of the rate, so a long run never drifts.

- Module: `contracts`
- Header: `include/motech/step.h`
- Source: `src/core/step.c`

## Types

- `MoTechStepClock`: Holds the rate, the whole nanoseconds since the tick origin, the part below one nanosecond and the ticks taken since the origin.

## Functions

- `motech_step_clock_init`: Sets the rate and clears the held time and the ticks taken.
- `motech_step_clock_add`: Adds the seconds and carries the part below a nanosecond, so no time is lost. One call adds at most 1e9 seconds.
- `motech_step_clock_take`: Returns true and counts one tick when the held time reaches its start.
- `motech_step_clock_drop`: Returns true when a tick was still due and sets the held time back to the last tick taken, so the alpha is 0.
- `motech_step_clock_retime`: Starts a new tick origin at the new rate with the same fraction of a tick held.
- `motech_step_clock_alpha`: Returns the fraction of a tick that is held past the last tick taken.

---

## Related

- Module: `contracts`
- Uses:
  - [safety](../../include/motech/safety.md)
  - [status](../../include/motech/status.md)
  - [plugin](plugin.md)
- Used By:
  - [death_handoff](../character_blend/death_handoff.md)
