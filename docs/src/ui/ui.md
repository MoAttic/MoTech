<!-- motech:generated, do not edit by hand -->
[Prev](support_tap.md) | [Up](../../Home.md) | [Next](ui_region.md)

# ui

UI math: 9 slice, safe zone, anchors, refresh rate independent transitions, page enter and exit with a page stack, and motion shapes. A caller MUST advance a transition or a page by elapsed time, never by a frame count, and MUST NOT stretch art to fit a screen shape.

- Module: `ui`
- Header: `include/motech/ui.h`
- Source: `src/ui/ui.c`

## Types

- `MoTechRect`: Holds the origin x, y and the size w, h as floats.
- `MoTechInsets`: Holds the left, top, right and bottom insets.
- `MoTechAnchor`: Names the corner or the center that an element hangs on.
- `MoTechUiLayout`: Holds the screen, the safe rectangle and the center column.
- `MoTechUiBox`: Holds the width, the height and the two offsets.
- `MoTechUiTransition`: Holds the start value, the end value, the duration and the elapsed time.
- `MoTechUiPhase`: Names where a page is between shut and fully shown.
- `MoTechUiPage`: Holds the phase, the two durations in seconds and the progress from 0 shut to 1 shown.
- `MoTechUiStackEntry`: Holds the caller's id of the page and its state.
- `MoTechUiStack`: Holds the pages that are not shut yet and their count.
- `MoTechUiEdge`: Names the side that a page slides in from.
- `MoTechUiDoors`: Names a sideways or an up and down door.

## Functions

- `motech_ui_nine_slice`: Splits the rectangle into nine parts around the insets.
- `motech_ui_safe_rect`: Returns the rectangle left inside the safe zone.
- `motech_ui_layout_compute`: Fills the layout for the screen size, the safe percent and the aspect limit.
- `motech_ui_anchor_rect`: Returns the rectangle of an element of the box size at the anchor.
- `motech_ui_approach`: Moves current toward target at the rate over dt.
- `motech_ui_smooth`: Moves current toward target at the rate over dt in the smoothed variant.
- `motech_ui_transition_start`: Sets the endpoints and the duration and resets the elapsed time.
- `motech_ui_transition_advance`: Adds dt to the elapsed time, up to the duration.
- `motech_ui_transition_value`: Returns the value between from and to for the elapsed time.
- `motech_ui_transition_done`: Returns true when the elapsed time has reached the duration.
- `motech_ui_page_init`: Stores the durations and shuts the page.
- `motech_ui_page_open`: Moves a shut or exiting page to MOTECH_UI_ENTER.
- `motech_ui_page_close`: Moves an entering or open page to MOTECH_UI_EXIT.
- `motech_ui_page_advance`: Moves the progress and ends the phase at MOTECH_UI_OPEN or MOTECH_UI_CLOSED.
- `motech_ui_page_value`: Returns 0 for shut through 1 for shown.
- `motech_ui_stack_push`: Opens the page of the id as the top entry.
- `motech_ui_stack_pop`: Closes that page. It stays in the stack until it is shut.
- `motech_ui_stack_close`: Sends all entries to MOTECH_UI_EXIT.
- `motech_ui_stack_advance`: Moves all entries as motech_ui_page_advance does.
- `motech_ui_stack_cover`: Returns the largest value of the entries above the index.
- `motech_ui_slide_rect`: Returns the rectangle just past the edge at 0 and at rest at 1.
- `motech_ui_door_rects`: Writes the left and right halves, or the top and bottom halves, moved outward by open.
- `motech_ui_expand_rect`: Returns a centered part of the rectangle, across wide and down tall.
- `motech_ui_stage`: Returns 0 up to from, 1 from to on and the straight part between.

---

## Related

- Module: `ui`
- Uses:
  - [status](../../include/motech/status.md)
- Used By:
  - [conformance](../core/conformance.md)
  - [render](../render/render.md)
  - [extract_screen](extract_screen.md)
  - [inset_screen](inset_screen.md)
  - [support_tap](support_tap.md)
  - [ui_region](ui_region.md)
  - [ui_screen](ui_screen.md)
