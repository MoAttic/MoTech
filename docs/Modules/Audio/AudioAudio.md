<!-- cakeunbake:generated, do not edit by hand -->

# AudioAudio

Source: `src/audio/audio.c`

## struct Voice

```c
struct Voice
```

No docblock yet.

## struct MoTechSoftMixer

```c
struct MoTechSoftMixer
```

No docblock yet.

## motech_audio_api_complete

```c
bool motech_audio_api_complete(const MoTechAudioApi *a);
```

No docblock yet.

## to_q12

```c
static int64_t to_q12(float v);
```

No docblock yet.

## find_voice

```c
static Voice *find_voice(MoTechSoftMixer *m, int id);
```

No docblock yet.

## sm_play_pcm

```c
static int sm_play_pcm(void *self, const MoTechPlayDesc *d);
```

No docblock yet.

## sm_stop_voice

```c
static int sm_stop_voice(void *self, int voice);
```

No docblock yet.

## sm_set_gain

```c
static int sm_set_gain(void *self, int voice, float gain);
```

No docblock yet.

## clip16

```c
static int16_t clip16(int32_t v);
```

No docblock yet.

## sm_mix_frames

```c
static int sm_mix_frames(void *self, int16_t *out, size_t frames);
```

No docblock yet.

## motech_soft_mixer_create

```c
MoTechSoftMixer *motech_soft_mixer_create(uint32_t sample_rate, MoTechCvarRegistry *cvars);
```

No docblock yet.

## motech_soft_mixer_destroy

```c
void motech_soft_mixer_destroy(MoTechSoftMixer *m);
```

No docblock yet.

## motech_soft_mixer_api

```c
const MoTechAudioApi *motech_soft_mixer_api(const MoTechSoftMixer *m);
```

No docblock yet.

## motech_soft_mixer_active_voices

```c
size_t motech_soft_mixer_active_voices(const MoTechSoftMixer *m);
```

No docblock yet.

## le16

```c
static uint32_t le16(const uint8_t *p);
```

No docblock yet.

## le32

```c
static uint32_t le32(const uint8_t *p);
```

No docblock yet.

## motech_audio_wav_load

```c
int motech_audio_wav_load(const void *data, size_t size, MoTechPcm *out);
```

No docblock yet.

## motech_pcm_release

```c
void motech_pcm_release(MoTechPcm *pcm);
```

No docblock yet.
