<!-- motech:generated, do not edit by hand -->
[Prev](music.md) | [Up](../../Home.md) | [Next](music_meta.md)

# music_catalog

The music of a game as data: named cues, the songs of each and how a song is picked. The names belong to the packs, and the engine knows none of them. Every layer of a vfs may hold a MOTECH_MUSIC_FILE. A cue of a higher layer takes the place of the whole cue of the same name. A song needs no entry to be replaced. A file with the path of a listed song and the ending .ogg or .wav, in a higher layer, plays in its place. So does music/<cue>.ogg or .wav for all songs of a cue, when it lies in a layer above the cue and is no replacement of one listed song.

- Module: `music_catalog`
- Header: `include/motech/music_catalog.h`
- Source: `src/audio/music_catalog.c`

## Types

- `MoTechMusicPick`: FIRST always takes the first song. RANDOM draws any song. SHUFFLE plays every song once before one comes again, and never one twice in a row. SEQUENCE goes through the list in order and starts over.
- `MoTechMusicTransition`: CROSSFADE fades in over the old song. AFTER_FADE_OUT waits until the old one is silent.
- `MoTechMusicCue`: Holds what the highest layer with this cue says. loop is off for a stinger. range is the loop that the document sets for its own songs, or none, and then the file of a song tells it.
- `MoTechMusicChoice`: Names the cue that gives the song, which is a fallback when the asked cue has none, the path for motech_vfs_read and the layer that holds the file. replaced tells that the file comes from a layer above the cue, so the range of the cue is not meant for it.
- `MoTechMusicCatalog`: Holds the cues, their songs and what each cue played last.

## Functions

- `motech_music_catalog_load`: Reads MOTECH_MUSIC_FILE of each layer from the lowest up, then finds the file of each song. A song without a file is left out. A game loads again after its layers changed, and a refused load leaves its old catalog alone.
- `motech_music_catalog_destroy`: Releases the catalog with every cue and path in it. Null is ignored.
- `motech_music_catalog_count`: Returns the number of cues of all layers, each name once.
- `motech_music_catalog_at`: Returns the cue at the index, in the order in which the names first came.
- `motech_music_catalog_find`: Returns the cue, also one that has no song and only falls back.
- `motech_music_catalog_pick`: Goes along the fallbacks to the first cue with a song and picks by the rule of that cue. Each call moves the shuffle or the sequence on, so a game calls it once when a cue starts.
- `motech_music_catalog_recall`: Gives the choice of a cue with this path again and moves nothing on, for a cue that comes back from a MoTechMusicStack.
- `motech_music_choice_loop`: Takes the range of the cue for a song of its own layer, else the loop that the file is tagged with, else the whole song. A stinger plays once. meta may be null for a file without tags.
- `motech_music_choice_play`: Gives the track to motech_music_play or motech_music_play_after with the transition and the fade of the cue, and moves it to the gain of the cue. The track holds decoded samples or a live source. A call for the song that plays changes nothing.

---

## Related

- Module: `music_catalog`
- Uses:
  - [pack_fault](../../include/motech/pack_fault.md)
  - [safety](../../include/motech/safety.md)
  - [status](../../include/motech/status.md)
  - [music](music.md)
  - [music_meta](music_meta.md)
  - [music_stack](music_stack.md)
  - [rng](../core/rng.md)
  - [vfs](../pack/vfs.md)
- Used By: none
