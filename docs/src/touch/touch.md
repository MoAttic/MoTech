<!-- motech:generated, do not edit by hand -->
[Prev](../sim/sim_ops.md) | [Up](../../Home.md) | [Next](../ui/extract_screen.md)

# touch

Touch controls: a list of zones on a surface, where each zone is a stick, a drag or a button. A step turns the finger set into input events. A title brings its own list or takes the ready made one of motech_touch_layout. A state MUST pass through motech_touch_state_init before the first step.

- Module: `touch`
- Header: `include/motech/touch.h`
- Source: `src/touch/touch.c`

## Types

- `MoTechTouchZoneKind`: A stick writes two axes, a drag writes one motion and a button writes its edges.
- `MoTechTouchZone`: Holds the kind, the event code that the zone writes and its place in surface units.
- `MoTechTouchLayout`: Holds the surface size and a list of zones. The events of a step follow the order of the list. Zones may overlap: a button lies over a stick and a stick over a drag. The first of two zones of one kind wins.
- `MoTechTouchPoint`: Holds the finger id, its position as fractions of the surface (0 to 1 on each axis, y down) and whether the finger is touching.
- `MoTechTouchFinger`: Holds the id, the kind and the code of the zone that owns it and the last position in surface units.
- `MoTechTouchState`: Remembers which zone owns each finger.
- `MoTechTouchFrame`: Points at count finger samples.
- `MoTechTouchEvents`: Holds count events in items. Releases of zones that left the list come first, then the events of each zone in the order of the list.

## Functions

- `motech_touch_state_init`: Clears every tracked finger.
- `motech_touch_layout`: Writes a list of one stick, one drag that turns the view and four buttons, in this order. On a wide surface the stick zone is the left half and the buttons form a two by two grid in the lower right. On a tall one the stick zone is the lower left and the buttons sit in the lower right. A square surface uses the wide layout.
- `motech_touch_step`: Takes every finger that is down this step. A finger missing from the set, or with down false, has lifted. A new finger goes to the free button under it, else to the free stick under it, else to the drag under it, else to the first drag of the list. Without a drag it does nothing. A stick or a button keeps its finger until it lifts. A stick writes both axes every step in -1 to 1, where up on screen is positive y, and zero on both when its finger lifts. A drag whose fingers moved writes one motion event with the summed raw deltas in surface units, held in the float range. A button writes value 1 when it is pressed and 0 when its finger lifts. A finger of a drag or of no zone that slides from outside a free button into it presses it and adds no delta on that step. A layout may change between two steps. A finger keeps its zone while the list has the same kind and code. Otherwise the zone is released, and the finger belongs to no zone.

---

## Related

- Module: `touch`
- Uses:
  - [safety](../../include/motech/safety.md)
  - [status](../../include/motech/status.md)
  - [input](../input/input.md)
  - [viewport](../viewport/viewport.md)
- Used By: none
