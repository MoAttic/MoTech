<!-- motech:generated, do not edit by hand -->
[Prev](music_meta.md) | [Up](../../Home.md) | [Next](../character/character_clips.md)

# music_stack

The names of music cues and the stack of the cues that wait under the one that plays. A game pushes a cue for a passing state and pops it to go back to the song before, at the frame where it was left. Nothing here allocates or plays.

- Module: `audio`
- Header: `include/motech/music_stack.h`
- Source: `src/audio/music_stack.c`

## Types

- `MoTechMusicContext`: Names the cue, the song that was picked for it and the frame where that song goes on. path is the one of a MoTechMusicChoice, so a cue with many songs goes back to the same one. It is empty for a song without a file.
- `MoTechMusicStack`: Holds the cue that plays on top of those that wait.

## Functions

- `motech_music_cue_valid`: Returns true for parts of a to z, 0 to 9, '_' and '-' with one '/' between two, such as "level/harbor".
- `motech_music_stack_push`: Saves left_frame, the motech_music_position of the song that plays, in the cue that was on top and puts next over it. On an empty stack left_frame does not count.
- `motech_music_stack_pop`: Writes the cue that is on top now, whose start_frame is where its song was left. After the last cue that is an empty context, so the game stops its music.
- `motech_music_stack_replace`: Puts next in the place of the top cue. The cues under it stay as they are. On an empty stack it is the first cue.
- `motech_music_stack_top`: Returns the cue that plays, or nullptr on an empty stack.

---

## Related

- Module: `audio`
- Uses:
  - [safety](../../include/motech/safety.md)
  - [status](../../include/motech/status.md)
- Used By:
  - [music_catalog](music_catalog.md)
