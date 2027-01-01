<!-- motech:generated, do not edit by hand -->
[Prev](../light_scene/light_scene.md) | [Up](../../Home.md) | [Next](look_mailbox.md)

# look

Camera look at the rate of the input, and the relative capture decision, with no device, window or renderer facts in it. A look is a plain value and nothing here locks, so one thread owns it and MUST share it with other threads through motech/look_mailbox.h.

- Module: `look`
- Header: `include/motech/look.h`
- Source: `src/look/look.c`

## Types

- `MoTechLookTune`: Holds the radians per mouse count, the radians per second of a stick at full deflection, the two pitch limits and a flag that flips the pitch of the mouse and the stick.
- `MoTechLook`: Holds the yaw and pitch in radians, the yaw turned since the last reset without any wrap, and the generation that each reset raises. A positive yaw turns counter clockwise seen from above and a positive pitch looks up, in the right handed +Y up world of the scene.
- `MoTechLookAngles`: Holds a yaw and a pitch.
- `MoTechLookBasis`: Holds the unit vectors to the right, up and forward of the view.
- `MoTechLookRotation`: Holds a 3x3 rotation, column major, with x right, y up and z back.
- `MoTechCaptureInput`: Holds whether a mouse exists, whether the window has focus, and whether a menu, the console, a pause or touch mode is up.
- `MoTechCaptureDecision`: Says whether to capture the mouse in relative mode and whether to show the system cursor.

## Functions

- `motech_look_mouse`: Scales the counts by the tune and turns the view at once. The pitch stops at its limits, so a count past a limit is dropped and the first count back moves the view.
- `motech_look_stick`: Scales the deflections, each from -1 to 1, by the rates of the tune and by the seconds, and turns the view like the mouse does. The caller applies its dead zone first.
- `motech_look_turn`: Adds the angles and stops the pitch at its limits. The invert flag does not apply.
- `motech_look_reset`: Writes the angles with the pitch inside its limits, clears the turned yaw and raises the generation by one.
- `motech_look_consume`: Writes to moved what the view turned from the snapshot of the last tick to the look of now, then makes now the snapshot of the last tick. It works at any tick rate.
- `motech_look_basis`: Turns the camera by the yaw around the world up axis and then by the pitch around its own right axis.
- `motech_look_rotation`: Writes the matrix that takes a direction in the camera space of from into the camera space of to. A renderer puts it in front of the view matrix of the tick.
- `motech_look_capture_decide`: Captures relative only when a mouse exists and the window has focus and no menu, console, pause or touch mode is up. The system cursor shows when a mouse exists and the capture is off.

---

## Related

- Module: `look`
- Uses:
  - [status](../../include/motech/status.md)
  - [vec3](../../include/motech/vec3.md)
- Used By:
  - [gyro](../gyro/gyro.md)
  - [look_mailbox](look_mailbox.md)
