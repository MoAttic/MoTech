#include "motech/audio.h"

#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

constexpr int64_t UNITY = 4096; /* Q12 */
constexpr uint32_t MIN_RATE = 8000;
constexpr uint32_t MAX_RATE = 192000;
constexpr uint64_t MAX_FRAMES = 1ull << 30;
constexpr size_t MIX_BLOCK_FRAMES = 256; /* the mixer sums on the stack in blocks of this size */
constexpr uint32_t MS_PER_SECOND = 1000;
constexpr float FULL_SCALE = 1.0f;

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

/** Adds the next frames of one voice to the sum and frees a one shot that ended. */
static void mix_voice(Voice *v, int32_t *acc, size_t frames, int64_t master, int64_t music) {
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
                return;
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
    if (!v->loop && v->pos >= end) {
        v->id = 0;
    }
}

static int sm_mix_frames(void *self, int16_t *out, size_t frames) {
    MoTechSoftMixer *m = (MoTechSoftMixer *)self;
    if (!m || frames > (size_t)INT_MAX || (frames > 0 && !out)) {
        return MOTECH_ERR_INVALID;
    }
    int64_t master = m->volume ? to_q12(m->volume->value) : UNITY;
    int64_t music = m->music ? to_q12(m->music->value) : UNITY;
    int32_t acc[MIX_BLOCK_FRAMES * 2u];
    for (size_t done = 0; done < frames;) {
        size_t block = frames - done < MIX_BLOCK_FRAMES ? frames - done : MIX_BLOCK_FRAMES;
        memset(acc, 0, sizeof(acc));
        for (size_t vi = 0; vi < MOTECH_AUDIO_MAX_VOICES; vi++) {
            if (m->voices[vi].id != 0) {
                mix_voice(&m->voices[vi], acc, block, master, music);
            }
        }
        for (size_t i = 0; i < block * 2u; i++) {
            out[done * 2u + i] = clip16(acc[i]);
        }
        done += block;
    }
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

/** True when every sample of the run is a finite number. */
static bool all_finite(const float *samples, size_t count) {
    for (size_t i = 0; i < count; i++) {
        if (!isfinite(samples[i])) {
            return false;
        }
    }
    return true;
}

/** Counts an interleaved sample on its side when it is beyond full scale. */
static void count_clipped(MoTechAudioChannels *counts, size_t index, float sample) {
    if (fabsf(sample) <= FULL_SCALE) {
        return;
    }
    if (index % 2u == 0) {
        counts->left++;
    } else {
        counts->right++;
    }
}

/** True when the limiter can serve every bus without a null or a non finite sample. */
static bool buses_valid(const float *const *buses, size_t bus_count, size_t frames) {
    if (!buses || bus_count == 0 || bus_count > MOTECH_AUDIO_MAX_BUSES) {
        return false;
    }
    for (size_t b = 0; b < bus_count; b++) {
        if (!buses[b] || !all_finite(buses[b], frames * 2u)) {
            return false;
        }
    }
    return true;
}

int motech_audio_limit(const float *const *buses, size_t bus_count, float *out, size_t frames,
                       MoTechAudioStats *stats) {
    if (!stats || frames > (size_t)INT_MAX || (frames > 0 && !out) ||
        !buses_valid(buses, bus_count, frames)) {
        return MOTECH_ERR_INVALID;
    }
    for (size_t i = 0; i < frames * 2u; i++) {
        float sum = 0.0f;
        for (size_t b = 0; b < bus_count; b++) {
            count_clipped(&stats->bus_clipped[b], i, buses[b][i]);
            sum += buses[b][i] * MOTECH_AUDIO_BUS_HEADROOM;
        }
        if (fabsf(sum) > FULL_SCALE) {
            stats->limiter_touches++;
            sum = copysignf(FULL_SCALE, sum);
        }
        out[i] = sum;
        count_clipped(&stats->mix_clipped, i, out[i]);
    }
    return (int)frames;
}

int motech_audio_stats_pull(MoTechAudioStats *stats, const float *block, size_t frames,
                            size_t ring_fill, bool ran_dry) {
    if (!stats || frames > (size_t)INT_MAX || (frames > 0 && !block)) {
        return MOTECH_ERR_INVALID;
    }
    if (stats->pulls == 0 || ring_fill < stats->lowest_ring_fill) {
        stats->lowest_ring_fill = ring_fill;
    }
    stats->pulls++;
    stats->underruns += ran_dry ? 1u : 0u;
    for (size_t f = 0; f < frames; f++) {
        if (block[f * 2u] != 0.0f || block[f * 2u + 1u] != 0.0f) {
            stats->silent_hole = 0;
            continue;
        }
        stats->silent_frames++;
        stats->silent_hole++;
        if (stats->silent_hole > stats->longest_silent_hole) {
            stats->longest_silent_hole = stats->silent_hole;
        }
    }
    return (int)frames;
}

int motech_audio_dry_fade_init(MoTechAudioDryFade *fade, uint32_t sample_rate) {
    if (!fade || sample_rate < MIN_RATE || sample_rate > MAX_RATE) {
        return MOTECH_ERR_INVALID;
    }
    uint32_t length = (sample_rate * MOTECH_AUDIO_DRY_FADE_MS + MS_PER_SECOND / 2u) / MS_PER_SECOND;
    *fade = (MoTechAudioDryFade){.length = length, .dry = true};
    return MOTECH_OK;
}

/**
 * Writes one frame of the faded stream. The fade in and what is left of a fade out never add up to
 * more than one whole, so their sum stays within full scale.
 */
static void fade_frame(MoTechAudioDryFade *fade, float *frame, bool real) {
    if (!real && !fade->dry) {
        memcpy(fade->from, fade->last, sizeof(fade->from));
        fade->tail = fade->length;
        fade->rise = 0;
    }
    fade->dry = !real;
    if (fade->tail > 0) {
        fade->tail--;
    }
    if (real && fade->rise < fade->length) {
        fade->rise++;
    }
    bool faded = !real || fade->rise < fade->length;
    for (size_t ch = 0; ch < 2u; ch++) {
        if (faded) {
            float mixed = fade->from[ch] * (float)fade->tail;
            if (real) {
                mixed += frame[ch] * (float)fade->rise;
            }
            frame[ch] = mixed / (float)fade->length;
        }
        fade->last[ch] = frame[ch];
    }
}

int motech_audio_dry_fade_apply(MoTechAudioDryFade *fade, float *block, size_t frames,
                                size_t real_frames) {
    if (!fade || fade->length == 0 || frames > (size_t)INT_MAX || (frames > 0 && !block) ||
        real_frames > frames || !all_finite(block, real_frames * 2u)) {
        return MOTECH_ERR_INVALID;
    }
    for (size_t f = 0; f < frames; f++) {
        fade_frame(fade, block + f * 2u, f < real_frames);
    }
    return (int)frames;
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
