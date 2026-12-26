<!-- motech:generated, do not edit by hand -->
[Prev](../rollback/rollback.md) | [Up](../../Home.md) | [Next](../session/clock.md)

# seat

Per seat gamepad tuning: dead zones, response curves, vertical ratio, invert, trigger threshold with hysteresis, vibration level and the semantic face button layout. Pure math with no device calls. Each seat owns one MoTechSeatTuning, so seats never share state. A tuning MUST pass motech_seat_validate before it is used.

- Module: `seat`
- Header: `include/motech/seat.h`
- Source: `src/seat/seat.c`

## Types

- `MoTechSeatShape`: Names whether the dead zone works on the vector length or on each axis alone.
- `MoTechSeatCurve`: Names the curve applied to a stick magnitude after the dead zones.
- `MoTechSeatStickLayout`: Names which stick moves and which one looks.
- `MoTechSeatTuning`: Holds the rows of the gamepad settings. The move and the look dead zone are 0 to 50 percent and the outer one is 0 to 20 percent. The trigger threshold is 5 to 95 percent. The move and the look sensitivity are 1 to 32, where 16 is 1.0x. The look vertical ratio is 25 to 200 percent. The look stick and the move stick each invert x and y. The vibration switch is 0 or 1 and its strength is 0 to 100 percent. MoTechSeatShape, MoTechSeatCurve and MoTechSeatStickLayout name the other choices. It has no mouse field.
- `MoTechSeatVec`: Holds x and y, each about -1 to 1 for a stick.
- `MoTechSeatLayout`: Names which of the south and east face buttons confirms.
- `MoTechSeatFace`: Names the south, east, west or north face button.
- `MoTechSeatSemantic`: Names confirm, cancel, option or action.

## Functions

- `motech_seat_defaults`: Returns dead zones 24, 24 and 0 percent, radial shape, linear curve and trigger 50 percent. Sensitivities are 16, the vertical ratio is 100 and nothing is inverted. The sticks are default and vibration is on at 100.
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
- Uses:
  - [safety](../../include/motech/safety.md)
  - [status](../../include/motech/status.md)
- Used By:
  - [controller_types](../prompt/controller_types.md)
