<!-- motech:generated, do not edit by hand -->
[Prev](../decal/decal.md) | [Up](../../Home.md) | [Next](../frame_limit/frame_limit.md)

# display_mode

The menu choices that follow the display: the unique sizes of the Resolution option and the caps of the Frame Limit option. A host passes the modes that it detected on the active monitor, so no game holds a table of sizes or rates.

- Module: `display_mode`
- Header: `include/motech/display_mode.h`
- Source: `src/display_mode/display_mode.c`

## Types

- `MoTechDisplayMode`: Holds a size in the units of the host and a refresh rate in millihertz.
- `MoTechDisplaySize`: Holds a width and a height in the units of the host.

## Functions

- `motech_display_mode_sizes`: Writes each size once, rising by width and then by height.
- `motech_display_mode_frame_limits`: Writes Auto, then rising numeric caps, then Unlimited. The caps are each detected rate, the current rate, its whole divisors and multiples up to the factor and the console rate, each once and in whole hertz. Auto follows the current rate, or stays under it with VRR.

---

## Related

- Module: `display_mode`
- Uses:
  - [safety](../../include/motech/safety.md)
  - [status](../../include/motech/status.md)
  - [frame_limit](../frame_limit/frame_limit.md)
- Used By: none
