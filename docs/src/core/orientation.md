<!-- motech:generated, do not edit by hand -->
[Prev](gamemode_state.md) | [Up](../../Home.md) | [Next](picture_clock.md)

# orientation

The Screen Orientation setting of a game: its values, their stored words and labels, the default of a phone and of a PC, the request an Android Activity makes for each and the turn of the picture and of every pointer for the fixed angles. A turn counts quarter turns clockwise of the picture on the glass. The logical size is the one the game lays out, and the physical size is the one of the glass. A caller MUST check the status of a call before it reads an output.

- Module: `contracts`
- Header: `include/motech/orientation.h`
- Source: `src/core/orientation.c`

## Types

- `MoTechOrientation`: Names the three values that leave the picture upright and the four fixed angles.
- `MoTechOrientationHost`: Names a PC with its monitor and an Android device.
- `MoTechOrientationPoint`: Holds the x and y as floats, measured right and down.

## Functions

- `motech_orientation_key`: Returns "auto", "system", "landscape", "0", "90", "180" or "270".
- `motech_orientation_label`: Returns "AUTO", "SYSTEM", "LANDSCAPE", "0", "90", "180" or "270".
- `motech_orientation_parse`: Writes the value whose word is exactly the text.
- `motech_orientation_default`: A PC starts at 0 degrees and an Android device at landscape.
- `motech_orientation_turns`: Writes 1, 2 or 3 for 90, 180 and 270 degrees and 0 for every other value.
- `motech_orientation_android_request`: Writes the screenOrientation constant: fullSensor for auto, fullUser for system, sensorLandscape for landscape and nosensor for a fixed angle, whose turn the game draws itself.
- `motech_orientation_size`: Swaps width and height for an odd turn.
- `motech_orientation_point`: Takes a place measured from the top left of a physical surface, whose width and height glass holds as x and y, and writes the place measured from the top left of the logical surface. Normalized places take a glass of 1 by 1.
- `motech_orientation_delta`: Turns the vector back by the turn of the picture.

---

## Related

- Module: `contracts`
- Uses:
  - [status](../../include/motech/status.md)
- Used By:
  - [gpu](../gpu/gpu.md)
  - [gpu_backend](../gpu/gpu_backend.md)
  - [gpu_soft](../gpu/gpu_soft.md)
