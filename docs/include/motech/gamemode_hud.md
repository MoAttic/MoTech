<!-- motech:generated, do not edit by hand -->
[Prev](achievement_observer.md) | [Up](../../Home.md) | [Next](gpu_draw.md)

# gamemode_hud

The display of a game mode: numbers for one viewer, which each title draws in its own art. A mode MUST NOT put a word or a picture here. Include motech/gamemode.h, which includes this file.

- Module: `gamemode`
- Header: `include/motech/gamemode_hud.h`

## Types

- `MoTechGameHudKind`: Names a number that every title can draw. CLOCK and HOLD count ticks.
- `MoTechGameHudItem`: Gives a value and its limit.

---

## Related

- Module: `gamemode`
- Uses: none
- Used By:
  - [gamemode](../../src/core/gamemode.md)
