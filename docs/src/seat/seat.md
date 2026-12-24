<!-- motech:generated, do not edit by hand -->
[Prev](../rollback/rollback.md) | [Up](../../Home.md) | [Next](../session/clock.md)

# seat

Per seat gamepad tuning: dead zones, response curves, vertical ratio, invert, trigger threshold with hysteresis, vibration level and the semantic face button layout. Pure math with no device calls. Each seat owns one MoTechSeatTuning, so seats never share state.

- Module: `seat`
- Header: `include/motech/seat.h`
- Source: `src/seat/seat.c`

## Types

- `MoTechSeatShape`: Names whether the dead zone works on the vector length or on each axis alone.
- `MoTechSeatCurve`: Names the curve applied to a stick magnitude after the dead zones.
- `MoTechSeatStickLayout`: Names which stick moves and which one looks.
- `MoTechSeatTuning`: Holds the rows of the gamepad settings: move dead zone 0 to 50 percent, look dead zone 0 to 50 percent, outer dead zone 0 to 20 percent, shape (MoTechSeatShape), curve (MoTechSeatCurve), trigger threshold 5 to 95 percent, move and look sensitivity 1 to 32 where 16 is 1.0x, look vertical ratio 25 to 200 percent, stick invert x and y on the look stick, move invert x and y, stick layout (MoTechSeatStickLayout), vibration switch 0 or 1 and vibration strength 0 to 100 percent. It has no mouse field.
- `MoTechSeatVec`: Holds x and y, each about -1 to 1 for a stick.
- `MoTechSeatLayout`: Names which of the south and east face buttons confirms.
- `MoTechSeatFace`: Names the south, east, west or north face button.
- `MoTechSeatSemantic`: Names confirm, cancel, option or action.

## Functions

- `motech_seat_defaults`: Returns dead zones 24, 24 and 0 percent, radial shape, linear curve, trigger 50 percent, sensitivities 16, vertical ratio 100, no invert, default sticks, vibration on at 100.
- `motech_seat_validate`: Returns MOTECH_OK when each field is inside its range and each switch and enum field holds a defined value.
- `motech_seat_move`: Returns the move vector. The curve is always linear. The gain is sensitivity over 16 and the result is cut back to the unit circle. Invert x and y apply last.
- `motech_seat_look_shape`: Returns the look stick after the look dead zone, the outer dead zone, the shape and the look curve. The sensitivity is a gain the caller applies, between the two look steps.
- `motech_seat_look_scale`: Multiplies y by the vertical ratio over 100, then negates x for stick invert x and y for stick invert y.
- `motech_seat_trigger_down`: Takes the trigger travel 0 to 1 and whether the button was down. It goes down when the travel reaches the threshold and goes up when the travel falls below the threshold minus one tenth of full travel. Between the two it keeps its previous state.
- `motech_seat_rumble`: Returns 0 when vibration is off, else the vibration strength over 100.
- `motech_seat_semantic`: South confirm: south confirms, east cancels. East confirm: east confirms, south cancels. In both layouts west is action and north is option.

---

## Related

- Module: `seat`
- Uses: [status](../../include/motech/status.md)
- Used By: none
