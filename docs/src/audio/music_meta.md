<!-- motech:generated, do not edit by hand -->
[Prev](music_catalog.md) | [Up](../../Home.md) | [Next](music_stack.md)

# music_meta

What an Ogg Vorbis or a WAV file says about its song: the rate, the channels, the length and the frames of its loop. It reads headers alone and decodes no sample, so a game keeps its own decoder. Nothing here allocates, and no byte past the given size is read.

- Module: `audio`
- Header: `include/motech/music_meta.h`
- Source: `src/audio/music_meta.c`

## Types

- `MoTechMusicLoop`: Repeats the frames from start up to and without end. Its fields fill those of a MoTechMusicTrack as they are.
- `MoTechMusicMeta`: Holds the format, the count of frames and the loop that the file is tagged with.

## Functions

- `motech_music_meta_read`: Takes the loop of an Ogg Vorbis file from its comments LOOPSTART, LOOPEND and LOOPLENGTH, in any case. They count frames and LOOPEND is the first frame after the loop. A missing LOOPSTART is 0, LOOPEND wins over LOOPLENGTH, and without both the loop runs to the end. The loop of a WAV file is the first forward one of its smpl chunk. A file whose end is cut off tells the frames that are left.
- `motech_music_loop_settle`: Clamps the end to the frames of the song. A loop that has no frame left repeats the whole song. One that asks for no loop plays the song once.
- `motech_music_meta_loop`: Takes the tagged loop of the file, or the whole song without one. With looped off it is a stinger that plays once, whatever its tags say. frames is the count that the decoder gave.

---

## Related

- Module: `audio`
- Uses:
  - [safety](../../include/motech/safety.md)
  - [status](../../include/motech/status.md)
- Used By:
  - [music_catalog](music_catalog.md)
