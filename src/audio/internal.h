#ifndef MOTECH_AUDIO_INTERNAL_H
#define MOTECH_AUDIO_INTERNAL_H

#include <math.h>
#include <stddef.h>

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
