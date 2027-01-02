<!-- motech:generated, do not edit by hand -->
[Prev](audio_spatial.md) | [Up](../../Home.md) | [Next](gamepad_speaker.md)

# echo

An echo of any number of all pass sections on one delay line. A mixer keeps one for each bus and runs the effect send of the bus through it. The game gives the sections, so a cartridge keeps the room that it was written with.

- Module: `audio`
- Header: `include/motech/echo.h`
- Source: `src/audio/echo.c`

## Types

- `MoTechEchoSection`: Reads the line input and output frames ago, feeds the one into the other and adds its part to what is heard. lowpass is the share of the last output that the next one keeps.
- `MoTechEchoDesc`: The sections run in their order on each frame. An output of a section under silence is cut to zero, so a tail ends and never turns into slow denormal numbers.
- `MoTechEcho`: Holds the sound that still goes round and the sections it goes through.

## Functions

- `motech_echo_create`: Copies the sections and takes a line as long as their longest delay needs.
- `motech_echo_destroy`: Takes the line and the sections with it.
- `motech_echo_run`: Writes what is heard of the sections for each frame of send. An echo whose line holds nothing costs next to nothing until the next sound. wet may be send itself.

---

## Related

- Module: `audio`
- Uses:
  - [safety](../../include/motech/safety.md)
  - [status](../../include/motech/status.md)
- Used By: none
