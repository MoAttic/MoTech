<!-- motech:generated, do not edit by hand -->
[Prev](../gpu/gpu_texture.md) | [Up](../../Home.md) | [Next](../input/input.md)

# gyro

Gyro aim: readings of a gyro and an accelerometer become angles for motech_look_turn. A gyro turns the view like a mouse, by the exact angle the hands turned and never as a speed, so it adds to a stick with no special case. Each seat owns one MoTechGyro, which holds no pointer and no lock. Nothing here smooths, accelerates or cuts small turns. A caller MUST zero the gyro of a seat when another device takes the seat.

- Module: `gyro`
- Header: `include/motech/gyro.h`
- Source: `src/gyro/gyro.c`

## Types

- `MoTechGyroMode`: Names the five choices of a menu.
- `MoTechGyroSpace`: PLAYER takes the turn around the vertical of the room, however the device is held, and falls back to LOCAL until an accelerometer has shown where up is. LOCAL takes the turn around the up axis of the device alone. The pitch is the turn around the right axis of the device in both.
- `MoTechGyroTune`: Holds the mode, the space, the sensitivity, the vertical sensitivity as a part of it and one flip for each axis. The flips are apart from the invert_pitch of the look.
- `MoTechGyroHold`: Says whether the seat aims and whether it holds the gyro button.
- `MoTechGyroSpan`: Holds the least and the largest value of each axis.
- `MoTechGyro`: Holds the direction up and the drift of the gyro, both in the axes of the device, the times of the last readings and the quiet stretch that runs now.

## Functions

- `motech_gyro_active`: Returns what the mode makes of the hold.
- `motech_gyro_integrate`: Writes the yaw and the pitch that the reading adds to the view, for motech_look_turn. An accelerometer adds none and keeps the direction up. A device that lies still for a second shows its drift, which later readings lose. Both go on while the mode keeps the view still.

---

## Related

- Module: `gyro`
- Uses:
  - [status](../../include/motech/status.md)
  - [vec3](../../include/motech/vec3.md)
  - [input](../input/input.md)
  - [look](../look/look.md)
- Used By: none
