<!-- motech:generated, do not edit by hand -->
[Prev](../physics/ragdoll_profile.md) | [Up](../../Home.md) | [Next](../prompt/controller_types.md)

# pointer

Pointer: maps window coordinates into a letterboxed target, finds the box under the pointer and turns a stream of pointer events into UI gestures. The serial of an event MUST be greater than the last one.

- Module: `pointer`
- Header: `include/motech/pointer.h`
- Source: `src/pointer/pointer.c`

## Types

- `MoTechPointerPoint`: Holds the x and y position as floats.
- `MoTechPointerSurface`: Holds the window size in window units and the target size in target units. The target is shown at its own aspect, centered in the window, through motech_viewport_fit.
- `MoTechPointerBoxKind`: Names how a box reacts to a press.
- `MoTechPointerBox`: Holds the id, the kind, the box rectangle, whether it takes focus and, for a slider, the track rectangle. A slider MUST have a track with a positive size, other kinds ignore it.
- `MoTechPointerEventKind`: Names what the pointer did.
- `MoTechPointerButton`: Names the button of a press or release. Only the primary button acts.
- `MoTechPointerEvent`: Holds the serial, the kind, the button for a press or release and the point already mapped into target coordinates. A wheel event also holds the signed number of wheel steps.
- `MoTechPointerGestureKind`: Names what a step produced.
- `MoTechPointerGesture`: Holds the kind, the id of the box it targets and the level fraction of a set level. It also holds the direction of a turn or wheel turn.
- `MoTechPointerState`: Remembers the last consumed serial, the box a press began on and the slider being dragged. Start it with motech_pointer_state_init.

## Functions

- `motech_pointer_state_init`: Clears the state so the next serial can be any value from 1.
- `motech_pointer_map`: Fits the target aspect inside the window with motech_viewport_fit and writes the point as a position in the target. The fitted rectangle origin maps to 0 and its far edge to the target size. A point within float rounding of the fitted edge counts as on it and is clamped to it.
- `motech_pointer_hit`: Writes the index of the last focusable box whose rectangle holds the point. A box holds its left and top edge and not its right and bottom edge.
- `motech_pointer_step`: A move hovers the box under the pointer, or sets the level while a slider is dragged. A press on a slider track sets the level and starts a drag that lasts until release. A press on the left half of a stepper or tab turns minus one and on the right half turns one. A button activates when released on the box it was pressed on. A press of another button cancels a pending press or drag. A wheel over a box gives a wheel turn by the sign of the wheel. Back gives a back gesture. Anything else gives MOTECH_GESTURE_NONE.

---

## Related

- Module: `pointer`
- Uses:
  - [status](../../include/motech/status.md)
  - [viewport](../viewport/viewport.md)
- Used By: none
