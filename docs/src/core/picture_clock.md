<!-- motech:generated, do not edit by hand -->
[Prev](gamemode_state.md) | [Up](../../Home.md) | [Next](plugin.md)

# picture_clock

The time of the pictures. A display shows them evenly, but a loop wakes up a little early or late, and a step measured from one wake up to the next moves the world by that error. This clock is locked to the pictures instead. It reads no clock of its own and MUST be fed each wake up once.

- Module: `contracts`
- Header: `include/motech/picture_clock.h`
- Source: `src/core/picture_clock.c`

## Types

- `MoTechPictureClock`: Holds the last wake up, the time not yet given out, the period as the wake ups show it and the last run of even wake ups.

## Functions

- `motech_picture_clock_step`: Returns a whole number of periods, steered slowly to the measured time, so an early or late wake up moves nothing on the screen. A display that shows another rate than the named one, faster or slower, is followed by its last even wake ups and then locked at its own period. A period of 0 means no fixed rate, and the last even wake ups give every step.
- `motech_picture_clock_settle`: Returns the time to add to the step of a picture whose last alpha was exactly 0 or 1, as after a start or a dropped stall, where the least error runs no tick or two. It returns 0 for any other alpha.

---

## Related

- Module: `contracts`
- Uses:
  - [safety](../../include/motech/safety.md)
  - [plugin](plugin.md)
- Used By: none
