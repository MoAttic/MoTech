<!-- motech:generated, do not edit by hand -->
[Prev](../interp/interp.md) | [Up](../../Home.md) | [Next](../net/cookie.md)

# look

Late latched mouse look and the relative capture decision, with no device, window or renderer facts in it. Nothing here locks, so a caller with several threads MUST guard the latch.

- Module: `look`
- Header: `include/motech/look.h`
- Source: `src/look/look.c`

## Types

- `MoTechLookTune`: Holds the yaw and pitch radians per count and a flag that flips the pitch sign.
- `MoTechLookOffset`: Holds a yaw and a pitch offset.
- `MoTechLook`: Holds the pending offset that no picture has shown and the shown offset that pictures have. It also holds the carry the last picture showed above the pose of the tick, and the alpha of the latest picture.
- `MoTechCaptureInput`: Holds whether a mouse exists, whether the window has focus, and whether a menu, the console, a pause or touch mode is up.
- `MoTechCaptureDecision`: Says whether to capture the mouse in relative mode and whether to show the system cursor.

## Functions

- `motech_look_add`: Scales the counts by the tune (the pitch sign flips when invert_pitch is set) and adds the angles to the pending offset.
- `motech_look_take`: Writes the pending offset to out, moves it to the shown offset and clears pending. Returns true when the offset is not zero.
- `motech_look_picture`: Takes the pending counts, then writes everything the mouse moved since the last tick plus the carry that falls away as alpha rises. An alpha that is not finite or above 1 counts as 1 and below 0 counts as 0.
- `motech_look_tick`: Keeps the offset the last picture showed as the carry for the pictures after the tick and clears pending and shown.
- `motech_look_capture_decide`: Captures relative only when a mouse exists and the window has focus and no menu, console, pause or touch mode is up. The system cursor shows when a mouse exists and the capture is off.

---

## Related

- Module: `look`
- Uses:
  - [status](../../include/motech/status.md)
- Used By: none
