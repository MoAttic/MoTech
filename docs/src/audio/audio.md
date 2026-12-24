<!-- motech:generated, do not edit by hand -->
[Prev](../animation/animation.md) | [Up](../../Home.md) | [Next](../core/config.md)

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

## Functions

- `motech_audio_api_complete`: Returns true when every callback of the table is set.
- `motech_soft_mixer_create`: Returns a mixer for the sample rate, or nullptr on failure.
- `motech_soft_mixer_destroy`: Frees the mixer and its voices.
- `motech_soft_mixer_api`: Returns the table that drives the mixer.
- `motech_soft_mixer_active_voices`: Returns the number of voices that still play.
- `motech_audio_wav_load`: Decodes the WAV into 16 bit PCM or refuses with MOTECH_ERR_FORMAT.
- `motech_pcm_release`: Frees the samples of the pcm.

---

## Related

- Module: `audio`
- Uses:
  - [status](../../include/motech/status.md)
  - [cvar](../core/cvar.md)
- Used By:
  - [conformance](../core/conformance.md)
