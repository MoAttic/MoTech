<!-- motech:generated, do not edit by hand -->
[Prev](../look/look_mailbox.md) | [Up](../../Home.md) | [Next](../nav/nav.md)

# mouse_to_stick

Turns mouse counts into the levels of an analog stick, for a game that reads only a stick. It undoes the dead zone and the response curve of the game, each axis on its own, and has no smoothing. Nothing here locks, so the caller MUST keep one state on one thread.

- Module: `mouse_to_stick`
- Header: `include/motech/mouse_to_stick.h`
- Source: `src/mouse_to_stick/mouse_to_stick.c`

## Types

- `MoTechStickProfile`: Holds the travel the game ignores and the travel where it reaches full speed, both as parts of the full travel, the exponent of its response curve, its full turn speed, its tick rate, the turn that a fast flick may carry to later ticks and the stick levels from the center to one end.
- `MoTechMouseStick`: Holds the degrees waiting on each axis as fractions.
- `MoTechStickSensitivity`: Holds one scale for each axis. A negative scale flips the axis.
- `MoTechStickLevels`: Holds the level of each axis in steps from the center.

## Functions

- `motech_mouse_to_stick_add`: Adds the counts, whole or fractional, as degrees to the waiting turn.
- `motech_mouse_to_stick_sample`: Picks for each axis the highest level that does not turn past the waiting turn, takes that turn away and keeps the rest. A turn below the smallest level but above half of it gives that level. At full speed the rest is cut to the overflow budget.

---

## Related

- Module: `mouse_to_stick`
- Uses:
  - [status](../../include/motech/status.md)
  - [plugin](../core/plugin.md)
- Used By: none
