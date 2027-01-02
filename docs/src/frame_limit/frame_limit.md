<!-- motech:generated, do not edit by hand -->
[Prev](../frame_budget/frame_budget.md) | [Up](../../Home.md) | [Next](../glyph_cache/glyph_cache.md)

# frame_limit

The two picture pacing options that every game shares: Sync and Frame Limit. One Frame Limit holds Auto, a numeric cap or Unlimited, so a game MUST NOT add a second unlock toggle. The choices of Frame Limit and Resolution follow the modes a host detected, so no game holds a table of sizes or rates.

- Module: `frame_limit`
- Header: `include/motech/frame_limit.h`
- Source: `src/frame_limit/frame_limit.c`

## Types

- `MoTechSyncMode`: Names no synchronization, vertical sync or a variable refresh rate.
- `MoTechFrameLimitKind`: Follows the display, holds a numeric cap or holds no cap.
- `MoTechFrameLimit`: Names the kind, and the cap of a fixed choice.
- `MoTechFramePacer`: Holds the time at which the next frame is due.
- `MoTechDisplayMode`: Holds a size in the units of the host and a refresh rate in millihertz.
- `MoTechDisplaySize`: Holds a width and a height in the units of the host.
- `MoTechDisplayMonitor`: Holds the detected modes, the current refresh rate in millihertz and the field rate of the console in hertz.

## Functions

- `motech_sync_mode_parse`: Accepts exactly "off", "vsync" or "vrr".
- `motech_sync_mode_key`: Returns "off", "vsync" or "vrr", or nullptr for a value outside the modes.
- `motech_sync_mode_label`: Returns "Off", "VSync" or "VRR", or nullptr for a value outside the modes.
- `motech_frame_limit_parse`: Accepts "auto", "unlimited" or plain decimal digits within the numeric range, with no sign, space or leading zero.
- `motech_frame_limit_key`: Writes the text that motech_frame_limit_parse reads back as the same choice.
- `motech_frame_limit_label`: Writes "Auto", "Unlimited" or the number followed by " Hz".
- `motech_frame_limit_cap`: Auto gives the refresh of the active display, less the headroom with VRR. A numeric cap gives that number with every Sync mode. Unlimited gives MOTECH_FRAME_LIMIT_UNCAPPED. All rates are in millihertz.
- `motech_frame_pacer_admit`: Returns 1 when a frame is due and 0 when it is early. Frames keep an even grid at the cap. A loop that falls a whole frame behind starts a new grid and draws no burst to catch up.
- `motech_frame_limit_register`: Registers r_sync with the mode that the game names and r_frameLimit with "unlimited", so only the Sync mode paces the display until a player sets a cap. Makes both refuse any text that does not parse. A cvar that exists keeps its value.
- `motech_frame_limit_read`: Writes the Sync mode and the Frame Limit that are in force.
- `motech_display_mode_sizes`: Writes each size once, rising by width and then by height.
- `motech_display_mode_frame_limits`: Writes Auto, then rising numeric caps, then Unlimited. The caps are each detected rate, the current rate, its whole divisors and multiples up to the factor and the console rate, each once and in whole hertz. Auto follows the current rate, or stays under it with VRR.

---

## Related

- Module: `frame_limit`
- Uses:
  - [safety](../../include/motech/safety.md)
  - [status](../../include/motech/status.md)
  - [cvar](../core/cvar.md)
  - [text](../core/text.md)
- Used By: none
