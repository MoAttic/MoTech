<!-- motech:generated, do not edit by hand -->
[Prev](rom_screen.md) | [Up](../../Home.md) | [Next](ui_region.md)

# ui

UI math: 9 slice, safe zone, anchors and refresh rate independent transitions. A caller MUST advance a transition by elapsed time, never by a frame count.

- Module: `ui`
- Header: `include/motech/ui.h`
- Source: `src/ui/ui.c`

## Types

- `MoTechRect`: Holds the origin x, y and the size w, h as floats.
- `MoTechInsets`: Holds the left, top, right and bottom insets.
- `MoTechAnchor`: Names the corner or the center that an element hangs on.
- `MoTechUiLayout`: Holds the screen, the safe rectangle and the center column.
- `MoTechUiTransition`: Holds the start value, the end value, the duration and the elapsed time.

## Functions

- `motech_ui_nine_slice`: Splits the rectangle into nine parts around the insets.
- `motech_ui_safe_rect`: Returns the rectangle left inside the safe zone.
- `motech_ui_layout_compute`: Fills the layout for the screen size, the safe percent and the aspect limit.
- `motech_ui_anchor_rect`: Returns the rectangle of an element of size w by h at the anchor.
- `motech_ui_approach`: Moves current toward target at the rate over dt.
- `motech_ui_smooth`: Moves current toward target at the rate over dt in the smoothed variant.
- `motech_ui_transition_start`: Sets the endpoints and the duration and resets the elapsed time.
- `motech_ui_transition_advance`: Adds dt to the elapsed time, up to the duration.
- `motech_ui_transition_value`: Returns the value between from and to for the elapsed time.
- `motech_ui_transition_done`: Returns true when the elapsed time has reached the duration.

---

## Related

- Module: `ui`
- Uses:
  - [status](../../include/motech/status.md)
- Used By:
  - [conformance](../core/conformance.md)
  - [render](../render/render.md)
  - [rom_screen](rom_screen.md)
  - [ui_region](ui_region.md)
