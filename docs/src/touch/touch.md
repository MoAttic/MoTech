<!-- motech:generated, do not edit by hand -->
[Prev](../sim/sim_ops.md) | [Up](../../Home.md) | [Next](../ui/font.md)

# touch

Touch controls: a stick zone, a look zone and four buttons derived from any surface size and orientation, and a step that turns the finger set into input events.

- Module: `touch`
- Header: `include/motech/touch.h`
- Source: `src/touch/touch.c`

## Types

- `MoTechTouchLayout`: Holds the surface size, the stick zone, the look zone and the four button rectangles.
- `MoTechTouchPoint`: Holds the finger id, its position as fractions of the surface (0 to 1 on each axis, y down) and whether the finger is touching.
- `MoTechTouchRole`: Names the owner of a finger until it lifts.
- `MoTechTouchFinger`: Holds the id, the role, the button index for a button finger and the last position in surface units.
- `MoTechTouchState`: Remembers which finger owns the stick, the look and each button.
- `MoTechTouchFrame`: Points at count finger samples.
- `MoTechTouchEvents`: Holds count events in items, in the order stick axes, look motion, button edges.

## Functions

- `motech_touch_state_init`: Clears every tracked finger.
- `motech_touch_layout`: Writes the stick zone, the look zone and four buttons. In landscape the stick zone is the left half and the buttons form a two by two grid in the lower right. In portrait the stick zone is the lower left and the buttons sit in the lower right. A square surface uses the landscape layout.
- `motech_touch_step`: Takes every finger that is down this step. A finger missing from the set, or with down false, has lifted. The first new finger inside the stick zone owns the stick until it lifts and writes MOVE_X and MOVE_Y axis events every step in -1 to 1 (up on screen is positive y), and zero on both when it lifts. Every other new finger outside the buttons owns look and writes one LOOK motion event per step with the summed raw deltas in surface units. A finger inside a free button presses it, writes value 1, and writes value 0 when it lifts. A look finger that slides into a free button becomes that button finger. A stick finger never changes owner.

---

## Related

- Module: `touch`
- Uses: [status](../../include/motech/status.md), [input](../input/input.md), [viewport](../viewport/viewport.md)
- Used By: none
