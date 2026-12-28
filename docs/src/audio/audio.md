<!-- motech:generated, do not edit by hand -->
[Prev](../animation/animation.md) | [Up](../../Home.md) | [Next](audio_options.md)

# audio

The Audio plugin contract, the deterministic software mixer and the WAV loader. Borrowed samples MUST outlive every voice that plays them.

- Module: `audio`
- Header: `include/motech/audio.h`
- Source: `src/audio/audio.c`

## Types

- `MoTechPcm`: Holds a block of samples with its frame count, channel count and sample rate.
- `MoTechAudioClass`: Picks which volume cvars scale a voice.
- `MoTechPlayDesc`: Names the pcm, the class, the gain, the pan and whether the voice loops.
- `MoTechAudioApi`: Plays, stops and scales voices and mixes them into stereo frames on request.
- `MoTechSoftMixer`: Mixes up to MOTECH_AUDIO_MAX_VOICES voices into 16 bit stereo.
- `MoTechAudioChannels`: Holds one counter for the left and one for the right channel.
- `MoTechAudioStats`: Counts clipped samples of every bus and of the final mix, limiter touches, reported pulls, underruns and silent frames, and holds the open and the longest silent hole in frames and the lowest ring fill in frames.
- `MoTechAudioDryFade`: Remembers the fade position and the last frame written, so a fade carries across blocks of any size.

## Functions

- `motech_audio_api_complete`: Returns true when every callback of the table is set.
- `motech_soft_mixer_create`: Returns a mixer for the sample rate, or nullptr on failure.
- `motech_soft_mixer_destroy`: Frees the mixer and its voices.
- `motech_soft_mixer_api`: Returns the table that drives the mixer.
- `motech_soft_mixer_active_voices`: Returns the number of voices that still play.
- `motech_audio_limit`: Scales every bus by MOTECH_AUDIO_BUS_HEADROOM, sums them, clamps each sample of the sum to -1.0 through 1.0, counts each clamp as a limiter touch and returns the frame count.
- `motech_audio_stats_pull`: Counts the pull, an underrun when the ring ran dry, the silent frames and the longest silent hole across pulls, and keeps the lowest ring fill seen.
- `motech_audio_dry_fade_init`: Sets a fade of MOTECH_AUDIO_DRY_FADE_MS, so the first audio fades in.
- `motech_audio_dry_fade_apply`: Treats the first real_frames as ring audio and the rest as dry. It fades the last written frame out over the dry frames, fades returning audio in and returns the frame count.
- `motech_audio_wav_load`: Decodes the WAV into 16 bit PCM or refuses with MOTECH_ERR_FORMAT.
- `motech_pcm_release`: Frees the samples of the pcm.

---

## Related

- Module: `audio`
- Uses:
  - [safety](../../include/motech/safety.md)
  - [status](../../include/motech/status.md)
  - [music](music.md)
  - [cvar](../core/cvar.md)
  - [profiler](../core/profiler.md)
- Used By:
  - [audio_options](audio_options.md)
  - [music](music.md)
  - [conformance](../core/conformance.md)
