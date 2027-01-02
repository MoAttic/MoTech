<!-- motech:generated, do not edit by hand -->
[Prev](music_stack.md) | [Up](../../Home.md) | [Next](../character/character_clips.md)

# voice_run

The reader of a voice: a place in a sound that moves at any pitch, a curve between its samples and a fast way over the frames in which nothing but the place changes. A mixer keeps the fades, the releases and the voices themselves.

- Module: `audio`
- Header: `include/motech/voice_run.h`
- Source: `src/audio/voice_run.c`

## Types

- `MoTechVoiceCursor`: pos is the source frame in 32.32 fixed point and step is what one output frame adds.
- `MoTechVoiceWeights`: Scales its samples for the left channel, the right channel and the effect send.
- `MoTechVoiceBus`: stereo holds interleaved frames and send one sample for each of them.

## Functions

- `motech_voice_read`: Follows a Catmull-Rom curve through the four frames around the place and holds it inside 16 bit. A zero order hold would repeat each sample of a low rate and leave harsh mirror images above its band. A loop reads on at its start and a sound without one holds its last frame.
- `motech_voice_run_frames`: Returns the frames, up to the given ones, that stay clear of the start and the end of the sound and of the wrap of its loop. 0 means that the next frame needs motech_voice_read.
- `motech_voice_run`: Adds the same samples that motech_voice_read gives, moves the cursor past them and returns the last one, so a mixer knows where a cut voice stood.

---

## Related

- Module: `audio`
- Uses:
  - [safety](../../include/motech/safety.md)
  - [audio](audio.md)
- Used By: none
