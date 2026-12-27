<!-- motech:generated, do not edit by hand -->
[Prev](../decal/decal.md) | [Up](../../Home.md) | [Next](../gpu/gl_api.md)

# frame_limit

The two picture pacing options that every game shares: Sync and Frame Limit. One Frame Limit holds Auto, a numeric cap or Unlimited, so a game MUST NOT add a second unlock toggle.

- Module: `frame_limit`
- Header: `include/motech/frame_limit.h`
- Source: `src/frame_limit/frame_limit.c`

## Types

- `MoTechSyncMode`: Names no synchronization, vertical sync or a variable refresh rate.
- `MoTechFrameLimitKind`: Follows the display, holds a numeric cap or lifts the cap to the engine ceiling.
- `MoTechFrameLimit`: Names the kind, and the cap of a fixed choice.
- `MoTechFramePacer`: Holds the time at which the next frame is due.

## Functions

- `motech_sync_mode_parse`: Accepts exactly "off", "vsync" or "vrr".
- `motech_sync_mode_key`: Returns "off", "vsync" or "vrr", or nullptr for a value outside the modes.
- `motech_sync_mode_label`: Returns "Off", "VSync" or "VRR", or nullptr for a value outside the modes.
- `motech_frame_limit_parse`: Accepts "auto", "unlimited" or plain decimal digits within the numeric range, with no sign, space or leading zero.
- `motech_frame_limit_key`: Writes the text that motech_frame_limit_parse reads back as the same choice.
- `motech_frame_limit_label`: Writes "Auto", "Unlimited" or the number followed by " Hz".
- `motech_frame_limit_choice_count`: Returns the number of listed choices: Auto, the common numeric caps and Unlimited.
- `motech_frame_limit_choice`: Writes the choice at the index, from Auto first through rising caps to Unlimited.
- `motech_frame_limit_cap`: Auto gives the refresh of the active display, less the headroom with VRR, and never more than the ceiling. A numeric cap gives that number with every Sync mode. Unlimited gives the ceiling. All rates are in millihertz.
- `motech_frame_pacer_admit`: Returns 1 when a frame is due and 0 when it is early. Frames keep an even grid at the cap. A loop that falls a whole frame behind starts a new grid and draws no burst to catch up.
- `motech_frame_limit_register`: Registers r_sync with the mode that the game names and r_frameLimit with "unlimited", so only the Sync mode paces the display until a player sets a cap. Makes both refuse any text that does not parse. A cvar that exists keeps its value.
- `motech_frame_limit_read`: Writes the Sync mode and the Frame Limit that are in force.

---

## Related

- Module: `frame_limit`
- Uses:
  - [safety](../../include/motech/safety.md)
  - [status](../../include/motech/status.md)
  - [cvar](../core/cvar.md)
  - [text](../core/text.md)
- Used By: none
