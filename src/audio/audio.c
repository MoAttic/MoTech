#include "motech/audio.h"

#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

constexpr int64_t UNITY = 4096; /* Q12 */
constexpr uint32_t MIN_RATE = 8000;
constexpr uint32_t MAX_RATE = 192000;
constexpr uint64_t MAX_FRAMES = 1ull << 30;

typedef struct Voice {
    int id; /* 0 when free */
    const MoTechPcm *pcm;
    uint32_t audio_class;
    int64_t gain; /* Q12 */
    int64_t pan_l, pan_r;
    bool loop;
    uint64_t pos;  /* source frame in 32.32 fixed point */
    uint64_t step; /* source frames per output frame, 32.32 */
} Voice;

struct MoTechSoftMixer {
    MoTechAudioApi api;
    uint32_t rate;
    const MoTechCvar *volume;
    const MoTechCvar *music;
    Voice voices[MOTECH_AUDIO_MAX_VOICES];
    int next_id;
};

bool motech_audio_api_complete(const MoTechAudioApi *a) {
    return a && a->play_pcm && a->stop_voice && a->set_gain && a->mix_frames;
}

static int64_t to_q12(float v) {
    if (!(v > 0.0f)) {
        return 0;
    }
    if (v > 1.0f) {
        v = 1.0f;
    }
    return (int64_t)lroundf(v * (float)UNITY);
}

static Voice *find_voice(MoTechSoftMixer *m, int id) {
    if (id <= 0) {
        return nullptr;
    }
    for (size_t i = 0; i < MOTECH_AUDIO_MAX_VOICES; i++) {
        if (m->voices[i].id == id) {
            return &m->voices[i];
        }
    }
    return nullptr;
}

static int sm_play_pcm(void *self, const MoTechPlayDesc *d) {
    MoTechSoftMixer *m = (MoTechSoftMixer *)self;
    if (!m || !d || !d->pcm || !d->pcm->samples || d->pcm->frames == 0 ||
        d->pcm->frames >= MAX_FRAMES || (d->pcm->channels != 1 && d->pcm->channels != 2) ||
        d->pcm->sample_rate == 0 || d->pcm->sample_rate > 4 * MAX_RATE ||
        d->audio_class > MOTECH_AUDIO_MUSIC || !isfinite(d->gain) || !isfinite(d->pan)) {
        return MOTECH_ERR_INVALID;
    }
    if (m->next_id == INT_MAX) {
        return MOTECH_ERR_FULL;
    }
    Voice *v = nullptr;
    for (size_t i = 0; i < MOTECH_AUDIO_MAX_VOICES && !v; i++) {
        if (m->voices[i].id == 0) {
            v = &m->voices[i];
        }
    }
    if (!v) {
        return MOTECH_ERR_FULL;
    }
    float pan = d->pan < -1.0f ? -1.0f : (d->pan > 1.0f ? 1.0f : d->pan);
    v->pcm = d->pcm;
    v->audio_class = d->audio_class;
    v->gain = to_q12(d->gain);
    v->pan_l = pan > 0.0f ? to_q12(1.0f - pan) : UNITY;
    v->pan_r = pan < 0.0f ? to_q12(1.0f + pan) : UNITY;
    v->loop = d->loop;
    v->pos = 0;
    v->step = ((uint64_t)d->pcm->sample_rate << 32) / m->rate;
    v->id = ++m->next_id;
    return v->id;
}

static int sm_stop_voice(void *self, int voice) {
    MoTechSoftMixer *m = (MoTechSoftMixer *)self;
    Voice *v = m ? find_voice(m, voice) : nullptr;
    if (!v) {
        return MOTECH_ERR_NOT_FOUND;
    }
    v->id = 0;
    return MOTECH_OK;
}

static int sm_set_gain(void *self, int voice, float gain) {
    MoTechSoftMixer *m = (MoTechSoftMixer *)self;
    if (!isfinite(gain)) {
        return MOTECH_ERR_INVALID;
    }
    Voice *v = m ? find_voice(m, voice) : nullptr;
    if (!v) {
        return MOTECH_ERR_NOT_FOUND;
    }
    v->gain = to_q12(gain);
    return MOTECH_OK;
}

static int16_t clip16(int32_t v) {
    return (int16_t)(v > 32767 ? 32767 : (v < -32768 ? -32768 : v));
}

static int sm_mix_frames(void *self, int16_t *out, size_t frames) {
    MoTechSoftMixer *m = (MoTechSoftMixer *)self;
    if (!m || frames > (size_t)INT_MAX || (frames > 0 && !out)) {
        return MOTECH_ERR_INVALID;
    }
    int32_t *acc = frames ? (int32_t *)calloc(frames * 2u, sizeof(int32_t)) : nullptr;
    if (frames && !acc) {
        return MOTECH_ERR_NOMEM;
    }
    int64_t master = m->volume ? to_q12(m->volume->value) : UNITY;
    int64_t music = m->music ? to_q12(m->music->value) : UNITY;
    for (size_t vi = 0; vi < MOTECH_AUDIO_MAX_VOICES; vi++) {
        Voice *v = &m->voices[vi];
        if (v->id == 0) {
            continue;
        }
        int64_t g = v->gain * master / UNITY;
        if (v->audio_class == MOTECH_AUDIO_MUSIC) {
            g = g * music / UNITY;
        }
        int64_t wl = g * v->pan_l / UNITY;
        int64_t wr = g * v->pan_r / UNITY;
        const MoTechPcm *p = v->pcm;
        uint64_t end = (uint64_t)p->frames << 32;
        for (size_t f = 0; f < frames; f++) {
            if (v->pos >= end) {
                if (!v->loop) {
                    v->id = 0;
                    break;
                }
                v->pos %= end;
            }
            size_t idx = (size_t)(v->pos >> 32);
            int64_t l, r;
            if (p->channels == 1) {
                l = r = p->samples[idx];
            } else {
                l = p->samples[idx * 2u];
                r = p->samples[idx * 2u + 1u];
            }
            acc[f * 2u] += (int32_t)(l * wl / UNITY);
            acc[f * 2u + 1u] += (int32_t)(r * wr / UNITY);
            v->pos += v->step;
        }
        if (v->id != 0 && !v->loop && v->pos >= end) {
            v->id = 0;
        }
    }
    for (size_t i = 0; i < frames * 2u; i++) {
        out[i] = clip16(acc[i]);
    }
    free(acc);
    return (int)frames;
}

MoTechSoftMixer *motech_soft_mixer_create(uint32_t sample_rate, MoTechCvarRegistry *cvars) {
    if (sample_rate < MIN_RATE || sample_rate > MAX_RATE) {
        return nullptr;
    }
    MoTechSoftMixer *m = (MoTechSoftMixer *)calloc(1, sizeof(MoTechSoftMixer));
    if (!m) {
        return nullptr;
    }
    m->rate = sample_rate;
    if (cvars) {
        m->volume = motech_cvar_register(cvars, MOTECH_CVAR_S_VOLUME, "0.8", MOTECH_CVAR_ARCHIVE);
        m->music =
            motech_cvar_register(cvars, MOTECH_CVAR_S_MUSICVOLUME, "0.25", MOTECH_CVAR_ARCHIVE);
        if (!m->volume || !m->music) {
            free(m);
            return nullptr;
        }
    }
    m->api = (MoTechAudioApi){m, sm_play_pcm, sm_stop_voice, sm_set_gain, sm_mix_frames};
    return m;
}

void motech_soft_mixer_destroy(MoTechSoftMixer *m) {
    free(m);
}

const MoTechAudioApi *motech_soft_mixer_api(const MoTechSoftMixer *m) {
    return m ? &m->api : nullptr;
}

size_t motech_soft_mixer_active_voices(const MoTechSoftMixer *m) {
    size_t n = 0;
    for (size_t i = 0; m && i < MOTECH_AUDIO_MAX_VOICES; i++) {
        n += m->voices[i].id != 0;
    }
    return n;
}

static uint32_t le16(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8);
}

static uint32_t le32(const uint8_t *p) {
    return le16(p) | (le16(p + 2) << 16);
}

int motech_audio_wav_load(const void *data, size_t size, MoTechPcm *out) {
    if (!data || !out) {
        return MOTECH_ERR_INVALID;
    }
    memset(out, 0, sizeof(*out));
    const uint8_t *b = (const uint8_t *)data;
    if (size < 12 || memcmp(b, "RIFF", 4) != 0 || memcmp(b + 8, "WAVE", 4) != 0) {
        return MOTECH_ERR_FORMAT;
    }
    size_t pos = 12;
    bool have_fmt = false;
    uint32_t channels = 0, rate = 0, bits = 0;
    while (pos + 8 <= size) {
        uint32_t len = le32(b + pos + 4);
        const uint8_t *body = b + pos + 8;
        size_t room = size - pos - 8;
        if (len > room) {
            return MOTECH_ERR_FORMAT;
        }
        if (memcmp(b + pos, "fmt ", 4) == 0) {
            if (len < 16 || le16(body) != 1) {
                return MOTECH_ERR_FORMAT;
            }
            channels = le16(body + 2);
            rate = le32(body + 4);
            bits = le16(body + 14);
            if ((channels != 1 && channels != 2) || (bits != 8 && bits != 16) || rate == 0) {
                return MOTECH_ERR_FORMAT;
            }
            have_fmt = true;
        } else if (memcmp(b + pos, "data", 4) == 0) {
            if (!have_fmt) {
                return MOTECH_ERR_FORMAT;
            }
            size_t width = (size_t)(bits / 8u) * channels;
            size_t frames = len / width;
            if (frames == 0 || frames >= MAX_FRAMES) {
                return MOTECH_ERR_FORMAT;
            }
            size_t count = frames * channels;
            int16_t *samples = (int16_t *)malloc(count * sizeof(int16_t));
            if (!samples) {
                return MOTECH_ERR_NOMEM;
            }
            for (size_t i = 0; i < count; i++) {
                if (bits == 16) {
                    samples[i] = (int16_t)(uint16_t)le16(body + i * 2u);
                } else {
                    samples[i] = (int16_t)(((int)body[i] - 128) * 256);
                }
            }
            out->samples = samples;
            out->frames = frames;
            out->channels = channels;
            out->sample_rate = rate;
            return MOTECH_OK;
        }
        pos += 8 + (size_t)len + (len & 1u);
    }
    return MOTECH_ERR_FORMAT;
}

void motech_pcm_release(MoTechPcm *pcm) {
    if (pcm) {
        free(pcm->samples);
        memset(pcm, 0, sizeof(*pcm));
    }
}
