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
- `MoTechPlayDesc`: Names the pcm, the class, the gain, the pan, whether the voice loops, how long it fades once it is stopped or stolen and how much it matters when every voice is taken.
- `MoTechAudioApi`: Plays, stops and scales voices and mixes them into stereo frames on request. A plugin with an audio device MUST stop it when a host calls mix_frames.
- `MoTechAudioRank`: Holds the priority, the loudness and the start of one voice.
- `MoTechSoftMixer`: Mixes up to MOTECH_AUDIO_MAX_VOICES voices into 16 bit stereo.
- `MoTechAudioChannels`: Holds one counter for each channel, in the order of the bus: left first, then right.
- `MoTechAudioStats`: Counts clipped samples of every bus and of the final mix, limiter touches, reported pulls, underruns and silent frames, and holds the loudest sample of the sum, the open and the longest silent hole in frames and the lowest ring fill in frames.
- `MoTechAudioLimiter`: Remembers the gain and how long it stays, so the result does not depend on how the stream is cut into blocks.
- `MoTechAudioLimiterDesc`: Names the channel count, the sample rate, the ceiling and the gain of every bus.
- `MoTechAudioMix`: Names the buses, their count, the output and the frame count.
- `MoTechAudioDryFade`: Remembers the fade position and the last frame written, so a fade carries across blocks of any size.

## Functions

- `motech_audio_api_complete`: Returns true when every callback of the table is set.
- `motech_audio_release_frames`: Returns the frames that release_us lasts at the rate, rounded up, and those of MOTECH_AUDIO_RELEASE_US for 0. A release is a straight line: with n frames in all and k of them left the voice plays at k / n.
- `motech_audio_steal`: Returns the index of the quietest voice of the lowest priority, the oldest of equal ones. A new voice of a lower priority than that one, or of the same and quieter, does not play: the call returns MOTECH_ERR_FULL.
- `motech_soft_mixer_create`: Returns a mixer for the sample rate whose output stays within the ceiling, or nullptr.
- `motech_soft_mixer_destroy`: Frees the mixer and its voices.
- `motech_soft_mixer_api`: Returns the table that drives the mixer.
- `motech_soft_mixer_active_voices`: Returns the number of voices with a live id. A voice in its release has none.
- `motech_audio_limiter_init`: Takes the channel count, ceiling and bus_gain of the desc and sets the times for its rate, at a gain of 1.
- `motech_audio_limit`: Scales every bus by the bus_gain of the limiter and sums them. A sum beyond its ceiling turns the gain of all channels down in that very frame, so the wave keeps its shape and the sound its place. The gain stays for MOTECH_AUDIO_LIMIT_HOLD_MS and then comes back over MOTECH_AUDIO_LIMIT_RECOVER_MS. A mix that needs no limit passes bit for bit. Returns the frame count.
- `motech_audio_to_pcm16`: Rounds each sample to the nearest step, holds it within 16 bit and returns the sample count. The output of motech_audio_limit is never cut here.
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
  - [voice_run](voice_run.md)
  - [conformance](../core/conformance.md)
