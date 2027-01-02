<!-- motech:generated, do not edit by hand -->
[Prev](gamepad_speaker.md) | [Up](../../Home.md) | [Next](music_catalog.md)

# music

The music transport: one current track, never two songs that both play on. A new track takes the place of the old one in one call, which fades out under it or before it. A track is finished samples or a source that renders its frames live. Looping samples wrap from their loop end to their loop start at one exact frame. The soft mixer holds one transport and mixes it under s_volume and s_musicvolume. A host with its own mixer holds its own. Every change of loudness is a ramp of MOTECH_MUSIC_DECLICK_MS or more, so a replace, a stop, a fade, a hold or a release never jumps. Only motech_music_drain_create allocates. Samples and sources are borrowed and MUST outlive their sound, fade out included. A host that mixes on another thread locks around every call, or makes every call on that thread and takes its sources back through a drain.

- Module: `audio`
- Header: `include/motech/music.h`
- Source: `src/audio/music.c`

## Types

- `MoTechMusicBlock`: Names where the frames go, their count, the output rate and the place in the song. starts is set in the first call of a song, also when it plays again. frame is the start_frame of the track there, and a source goes to that place. It then grows by frames with each call, without a gap.
- `MoTechMusicSource`: render writes the next frames and returns how many it wrote. Fewer than asked end the song after them. The source keeps its own loops, one for each of its tracks if it likes, and a song that repeats always fills the block.
- `MoTechMusicTrack`: Names the samples and, for a looping song, the frames of its loop. A looping song plays from start_frame, then repeats the frames from loop_start up to and without loop_end. A live song names its source instead. start_frame is the place of a restored song, or 0.
- `MoTechMusicDeck`: Holds the track, its place and its own fade.
- `MoTechMusicSide`: Holds the level, where it goes and how fast.
- `MoTechMusicDrain`: Holds the sources that the transport has let go, oldest first, without a lock.
- `MoTechMusic`: Holds the current track, the one that fades out under it, what is left of a track that was cut while it faded, the hold, the gain of each side and whether the current track waits for silence.

## Functions

- `motech_music_init`: Sets the output rate and a gain of 1 on both sides.
- `motech_music_play`: Fades the track in over fade_frames or the shortest ramp, whichever is longer, while the old one fades out as long. A call for the current track changes nothing, so a game may make it every frame. A call for the track that still fades out turns it back from where it is, so no second copy starts. A third track cuts the one that fades out with the shortest ramp. A track that ended starts again at its start_frame.
- `motech_music_play_after`: Fades the old track out over fade_frames or the shortest ramp, whichever is longer, and only then starts the new one at its start_frame with the shortest ramp. The new one is current at once and waits at that frame. A track that already fades out keeps its fade. Another play or a stop drops a track that still waits. With nothing to fade it starts at once. A call for the current track changes nothing, and one for the track that still fades out turns it back, both as in motech_music_play.
- `motech_music_stop`: Fades it out over fade_frames or the shortest ramp, whichever is longer. A held transport is silent, so every song ends at once there and nothing of it is borrowed any more. A hold that comes during the fade, or whose ramp still runs, ends the song when it is silent. The hold itself stays.
- `motech_music_fade`: Moves the current track to level, from 0 to 1, over fade_frames or the shortest ramp, whichever is longer, and keeps it there. At 0 the track ends as a finished song does, so nothing renders it and a play starts it again. A track that waits starts at that level, or is dropped at once for 0. Every play of another track goes to level 1.
- `motech_music_hold`: A held transport ramps down over the shortest ramp and then keeps every place and fade, but for a song that was stopped. A release ramps it up again. A gameplay pause leaves music playing, so this is for a stop that silences music too, such as a window that loses focus.
- `motech_music_set_gain`: Moves the left and the right side to their gains, from 0 to 1, over ramp_frames or the shortest ramp, whichever is longer. They stay for every later song and come on top of the fades and of the gain of a mix. While nothing can be heard they are set at once. The effect send gets the mean of both.
- `motech_music_mix`: Adds frames interleaved stereo frames, at gain from 0 to 1, to the sums and moves the transport on. The caller clips the sums. A mono song goes to both sides. This mix has no effect bus, so the effect send of a live song is not heard.
- `motech_music_mix_send`: Does what motech_music_mix does and adds the effect send of a live song to send, one sample for each frame, under the same fades, hold and gain. The caller runs its effect, such as one reverb that it shares with other sounds, on the bus. Samples of a finished song send nothing.
- `motech_music_uses`: Returns true while the song is current or fades out. A game frees its samples only once this is false, under the same lock as the free.
- `motech_music_uses_source`: Returns true while the live song is current, waits or fades out. A game frees the source only once this is false, under the same lock as the free.
- `motech_music_active`: Returns true while a track sounds, waits, fades out or ramps down after a cut. A held transport keeps its tracks, so it stays active.
- `motech_music_current`: Returns the samples of the current track, or nullptr without one or with a live one.
- `motech_music_current_source`: Returns the source of the current track, or nullptr without one or with samples.
- `motech_music_position`: Returns the place of the current track, or 0 without one. The place of a live song is its start_frame and the count of frames that it played.
- `motech_music_drain_create`: Returns an empty drain for one transport.
- `motech_music_drain_destroy`: Releases the memory of the drain and leaves the sources alone. Null is ignored.
- `motech_music_set_drain`: From here on every source that was played comes out of the drain once the transport has let it go: after it ended, faded out, failed, was cut or was dropped while it waited. A source that a play turned back stays.
- `motech_music_drain_next`: Returns the source that the transport let go first, or nullptr when there is none. Its self is the data of the caller. A game polls until nullptr, such as once a frame, and then frees the source or plays it again.
- `motech_soft_mixer_music`: Returns the transport that mix_frames of the mixer plays under s_volume and s_musicvolume, or nullptr without a mixer. set_gameplay_hold leaves it playing.

---

## Related

- Module: `audio`
- Uses:
  - [audio](audio.md)
  - [plugin](../core/plugin.md)
- Used By:
  - [audio](audio.md)
  - [music_catalog](music_catalog.md)
