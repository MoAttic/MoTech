#ifndef MOTECH_AUDIO_INTERNAL_H
#define MOTECH_AUDIO_INTERNAL_H

#include <math.h>
#include <stddef.h>

#include "motech/audio.h"

/* A source may run at four times the highest mixer rate and is resampled down. */
constexpr uint32_t MOTECH_AUDIO_MAX_SOURCE_RATE_HZ = 4 * 192000;
constexpr uint64_t MOTECH_AUDIO_MAX_PCM_FRAMES = 1ull << 30;

/** True when a mixer can play the sound as it stands. */
static inline bool motech_audio_pcm_playable(const MoTechPcm *p) {
    bool stored = p && p->samples && p->frames != 0;
    if (!stored) {
        return false;
    }
    bool layout = p->channels == 1 || p->channels == 2;
    bool rated = p->sample_rate != 0 && p->sample_rate <= MOTECH_AUDIO_MAX_SOURCE_RATE_HZ;
    return p->frames < MOTECH_AUDIO_MAX_PCM_FRAMES && layout && rated;
}

/** True when every sample of the run is a finite number. */
static inline bool motech_audio_all_finite(const float *samples, size_t count) {
    for (size_t i = 0; i < count; i++) {
        if (!isfinite(samples[i])) {
            return false;
        }
    }
    return true;
}

#endif
