[Up](Home)

# Music of a Game

A game names a cue and the packs decide which song plays. Cue names belong to the game, and the engine knows none of them. A game brings its own decoder.

## Files

- Songs are `.ogg`, `.wav` or `.mid` files in `music/`, at most 64 MiB each. `audio/` takes `.ogg` and `.mid` songs, and a `.wav` there is a sound that a cue may also list.
- `motech_pack_validate_data` checks the header of a song by its own tag, whatever the ending of its name.
- `data/music.json` names the cues of one layer. Its schema is `schemas/motech.music.1.schema.json`.

```json
{
  "schema": "motech.music/1",
  "cues": {
    "level": {"tracks": ["music/day.ogg", "music/night.ogg"], "pick": "shuffle", "loop": true,
              "transition": "crossfade", "fade_ms": 1500, "gain": 0.8},
    "level/harbor": {"tracks": ["music/harbor.ogg"], "pick": "first", "loop": true,
                     "transition": "crossfade", "fade_ms": 1500, "gain": 0.8, "fallback": "level"},
    "victory": {"tracks": ["music/victory.ogg"], "pick": "first", "loop": false,
                "transition": "after_fade_out", "fade_ms": 250, "gain": 1}
  }
}
```

- `loop_start` and `loop_end` are optional and set the loop of every listed song, in frames. `fallback` is optional. Every other member is required.
- A cue without a song in any layer plays its fallback, along the whole chain. The name of a cue implies no fallback.

## Loops

`motech_music_meta_read` reads the loop that a file is tagged with.

| File | Loop |
| --- | --- |
| Ogg Vorbis | The comments `LOOPSTART` with `LOOPEND` or `LOOPLENGTH`, in frames. `LOOPEND` is the first frame after the loop |
| WAV | The first forward loop of the `smpl` chunk, whose last frame is part of the loop |

An end past the song is clamped. A broken or an empty loop repeats the whole song. A cue with `loop` off plays once, whatever its file says.

## Mods

Layers go from the base up through the mods in load order.

- A cue in the `data/music.json` of a higher layer replaces the whole cue of that name.
- Without any document, a file in a higher layer replaces a listed song when it has its path, or its path with the ending `.ogg` or `.wav`.
- A file `music/<cue>.ogg` or `.wav` in a layer above the cue replaces all songs of the cue, unless the cue lists a song of that name.
- A replaced song loops by its own tags and not by `loop_start` and `loop_end` of the cue.

A broken document refuses the whole load with a reason in words, and the game keeps its old catalog.

## Play a Cue

1. Load with `motech_music_catalog_load`, and again after the layers change.
2. Take a song with `motech_music_catalog_pick` once when a cue starts. Give it a generator for sound alone.
3. Read and decode the file. Ask `motech_music_choice_loop` for the loop and fill a `MoTechMusicTrack`, or name a live `MoTechMusicSource` in it.
4. Call `motech_music_choice_play`, which uses the transition, the fade and the gain of the cue.
5. Free the samples of a song only once `motech_music_uses` is false.

## Come Back to a Song

`MoTechMusicStack` holds up to 8 cues.

1. Push the cue of a passing state, with its path and the `motech_music_position` of the song that plays.
2. Pop it when the state ends. The result names the cue, the song and the frame from before.
3. Get that song with `motech_music_catalog_recall` and play it with this `start_frame`.

`motech_music_stack_replace` changes the top cue and keeps those under it.
