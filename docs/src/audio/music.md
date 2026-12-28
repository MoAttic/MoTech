<!-- motech:generated, do not edit by hand -->
[Prev](audio_spatial.md) | [Up](../../Home.md) | [Next](../character_blend/character_blend.md)

# music

The music transport: one current track, never two songs that both play on. A new track takes the place of the old one in one call, which fades out under it. A looping track wraps from its loop end to its loop start at one exact frame. The soft mixer holds one transport and mixes it under s_volume and s_musicvolume. A host with its own mixer holds its own. Every change of loudness is a ramp of MOTECH_MUSIC_DECLICK_MS or more, so a replace, a stop, a hold or a release never jumps. No call here allocates. Samples are borrowed and MUST outlive their sound, fade out included. A host that mixes on another thread locks around every call.

- Module: `audio`
- Header: `include/motech/music.h`
- Source: `src/audio/music.c`

## Types

- `MoTechMusicTrack`: Names the samples and, for a looping song, the frames of its loop. A looping song plays from frame 0, then repeats the frames from loop_start up to and without loop_end.
- `MoTechMusicDeck`: Holds the track, its place and its own fade.
- `MoTechMusic`: Holds the current track, the one that fades out under it, what is left of a track that was cut while it faded, and the hold.

## Functions

- `motech_music_init`: Sets the output rate.
- `motech_music_play`: Fades the track in over fade_frames or the shortest ramp, whichever is longer, while the old one fades out as long. A call for the current track changes nothing, so a game may make it every frame. A call for the track that still fades out turns it back from where it is, so no second copy starts. A third track cuts the one that fades out with the shortest ramp.
- `motech_music_stop`: Fades it out over fade_frames or the shortest ramp, whichever is longer.
- `motech_music_hold`: A held transport ramps down over the shortest ramp and then keeps every place and fade. A release ramps it up again. A gameplay pause leaves music playing, so this is for a stop that silences music too, such as a window that loses focus.
- `motech_music_mix`: Adds frames interleaved stereo frames, at gain from 0 to 1, to the sums and moves the transport on. The caller clips the sums. A mono song goes to both sides.
- `motech_music_uses`: Returns true while the song is current or fades out. A game frees its samples only once this is false, under the same lock as the free.
- `motech_music_current`: Returns the samples of the current track, or nullptr without one.
- `motech_music_position`: Returns the place of the current track, or 0 without one.
- `motech_soft_mixer_music`: Returns the transport that mix_frames of the mixer plays under s_volume and s_musicvolume, or nullptr without a mixer. set_gameplay_hold leaves it playing.

---

## Related

- Module: `audio`
- Uses:
  - [audio](audio.md)
- Used By:
  - [audio](audio.md)
