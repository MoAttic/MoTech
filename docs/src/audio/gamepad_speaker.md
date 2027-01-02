<!-- motech:generated, do not edit by hand -->
[Prev](echo.md) | [Up](../../Home.md) | [Next](music.md)

# gamepad_speaker

The speaker that some gamepads have in themselves, as a second output beside that of the game. A game mixes one mono bus for it and never learns which pad it is or how the sound gets there. A backend MUST stay inactive while no pad has a speaker.

- Module: `audio`
- Header: `include/motech/gamepad_speaker.h`
- Source: `src/audio/gamepad_speaker.c`

## Types

- `MoTechGamepadSpeakerApi`: present tells whether a speaker is open now. refresh looks for one again after devices came or went: it keeps the open one while that is there, else opens another or none. set_gain scales what is written, from 0 to 1. write queues mono frames where 1.0 is full scale, at the rate that the backend was made for, and limits what is louder.

## Functions

- `motech_gamepad_speaker_complete`: Returns true when every callback of the table is set.

---

## Related

- Module: `audio`
- Uses:
  - [safety](../../include/motech/safety.md)
  - [status](../../include/motech/status.md)
- Used By: none
