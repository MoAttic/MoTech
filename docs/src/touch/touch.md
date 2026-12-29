<!-- motech:generated, do not edit by hand -->
[Prev](../sim/sim_ops.md) | [Up](../../Home.md) | [Next](../ui/extract_screen.md)

# touch

Touch controls: a stick zone, a look zone and four buttons derived from any surface size and orientation. A step turns the finger set into input events. A state MUST pass through motech_touch_state_init before the first step.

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
- `motech_touch_layout`: Writes the stick zone, the look zone and four buttons. On a wide surface the stick zone is the left half and the buttons form a two by two grid in the lower right. On a tall one the stick zone is the lower left and the buttons sit in the lower right. A square surface uses the wide layout.
- `motech_touch_step`: Takes every finger that is down this step. A finger missing from the set, or with down false, has lifted. The first new finger inside the stick zone owns the stick until it lifts. It writes `MOVE_X` and `MOVE_Y` every step in -1 to 1, where up on screen is positive y. It writes zero on both when it lifts. Every other new finger that presses no button owns look. A step whose look fingers moved writes one `LOOK` motion event with the summed raw deltas in surface units, held in the float range. A new finger inside a free button presses it, writes value 1, and writes value 0 when it lifts. A look finger that slides from outside a free button into it becomes that button finger and adds no delta on that step. A stick finger never changes owner.

---

## Related

- Module: `touch`
- Uses:
  - [safety](../../include/motech/safety.md)
  - [status](../../include/motech/status.md)
  - [input](../input/input.md)
  - [viewport](../viewport/viewport.md)
- Used By: none
