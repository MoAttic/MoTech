#ifndef MOTECH_AUDIO_H
#define MOTECH_AUDIO_H

#include <stddef.h>
#include <stdint.h>

#include "motech/cvar.h"
#include "motech/status.h"

/* Archived cvars every Audio plugin honors. Both run from 0 to 1. */
#define MOTECH_CVAR_S_VOLUME "s_volume"           /* master, default 0.8 */
#define MOTECH_CVAR_S_MUSICVOLUME "s_musicvolume" /* music voices only, default 0.25 */

/* 16 bit signed PCM, interleaved. One or two channels. */
typedef struct MoTechPcm {
    int16_t *samples;
    size_t frames; /* one frame holds `channels` samples */
    uint32_t channels;
    uint32_t sample_rate;
} MoTechPcm;

typedef enum MoTechAudioClass {
    MOTECH_AUDIO_SFX = 0, /* scaled by s_volume */
    MOTECH_AUDIO_MUSIC    /* scaled by s_volume and s_musicvolume */
} MoTechAudioClass;

typedef struct MoTechPlayDesc {
    const MoTechPcm *pcm; /* borrowed: it must outlive the voice */
    uint32_t audio_class; /* MoTechAudioClass */
    float gain;           /* 0 to 1 */
    float pan;            /* -1 left, 0 center, 1 right */
    bool loop;
} MoTechPlayDesc;

/*
 * Audio plugin contract. Every callback is mandatory. A voice id is a positive
 * number that is never reused, so a stale id returns MOTECH_ERR_NOT_FOUND.
 */
typedef struct MoTechAudioApi {
    void *self;
    /* Returns a voice id, or a negative status (MOTECH_ERR_FULL when no voice is free). */
    int (*play_pcm)(void *self, const MoTechPlayDesc *desc);
    int (*stop_voice)(void *self, int voice);
    int (*set_gain)(void *self, int voice, float gain);
    /*
     * Writes `frames` interleaved stereo frames (2 * frames samples) and advances
     * every voice. A pull model, so the host drives the clock. Returns the frame
     * count or a negative status.
     */
    int (*mix_frames)(void *self, int16_t *out, size_t frames);
} MoTechAudioApi;

/* True when every callback of the table is set. */
bool motech_audio_api_complete(const MoTechAudioApi *api);

constexpr size_t MOTECH_AUDIO_MAX_VOICES = 32;

/*
 * Deterministic software mixer, the reference Audio plugin. All mixing is
 * integer math: sources resample by nearest frame, gains are Q12, the sum is
 * clipped to 16 bit. The same calls produce the same bytes everywhere.
 *
 * It registers s_volume and s_musicvolume (archived) in `cvars` and reads them
 * at every mix, so a console change is heard at once. `cvars` may be nullptr:
 * both volumes then stay at 1.
 */
typedef struct MoTechSoftMixer MoTechSoftMixer;

[[nodiscard]] MoTechSoftMixer *motech_soft_mixer_create(uint32_t sample_rate,
                                                        MoTechCvarRegistry *cvars);
void motech_soft_mixer_destroy(MoTechSoftMixer *mixer);
const MoTechAudioApi *motech_soft_mixer_api(const MoTechSoftMixer *mixer);
size_t motech_soft_mixer_active_voices(const MoTechSoftMixer *mixer);

/*
 * Reads a PCM WAV (RIFF, format 1, 8 or 16 bit, mono or stereo) from memory. The
 * samples are converted to 16 bit and heap allocated: release them with
 * motech_pcm_release. MOTECH_ERR_FORMAT for anything else, never reads out of bounds.
 */
int motech_audio_wav_load(const void *data, size_t size, MoTechPcm *out);
void motech_pcm_release(MoTechPcm *pcm);

#endif
