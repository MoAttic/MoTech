#include "motech/audio.h"

#include <float.h>
#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "internal.h"
#include "motech/music.h"
#include "motech/profiler.h"

constexpr int64_t UNITY = 4096; /* Q12 */
constexpr uint32_t MIN_RATE_HZ = 8000;
constexpr uint32_t MAX_RATE_HZ = 192000;
/* The fraction part of a source position and step. */
constexpr unsigned POSITION_FRACTION_BITS = 32;
/* The layout of a RIFF WAVE file. */
constexpr size_t RIFF_ID_BYTES = 4;
constexpr size_t RIFF_HEADER_BYTES = 12;
constexpr size_t WAVE_ID_OFFSET_BYTES = 8;
constexpr size_t CHUNK_HEADER_BYTES = 8;
constexpr size_t CHUNK_LENGTH_OFFSET_BYTES = 4;
constexpr uint32_t FMT_MIN_BYTES = 16;
constexpr size_t FMT_RATE_OFFSET_BYTES = 4;
constexpr size_t FMT_DEPTH_OFFSET_BYTES = 14;
constexpr uint32_t BYTE_BITS = 8;
constexpr uint32_t HALF_WORD_BITS = 16;
constexpr uint32_t PCM8_DEPTH_BITS = 8;
constexpr uint32_t PCM16_DEPTH_BITS = 16;
/* The unsigned 8 bit sample value of silence, and what scales a sample to 16 bit. */
constexpr int PCM8_SILENCE_LEVEL = 128;
constexpr int PCM8_TO_PCM16_RATIO = 256;
constexpr size_t MIX_BLOCK_FRAMES = 256; /* the mixer sums on the stack in blocks of this size */
constexpr uint32_t MS_PER_SECOND = 1000;
constexpr float FULL_SCALE = 1.0f;

/** One playing sound of the mixer with its gains and its place in the source. */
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

constexpr size_t CLASS_COUNT = MOTECH_AUDIO_UI + 1;
/* The classes with a volume cvar of their own. A UI voice takes that of the effects. */
constexpr size_t CVAR_COUNT = MOTECH_AUDIO_VOICE + 1;

/* The volume cvar of each such class, in class order, and its default. */
static const char *const CLASS_CVARS[CVAR_COUNT][2] = {
    {MOTECH_CVAR_S_SFXVOLUME, "1"},
    {MOTECH_CVAR_S_MUSICVOLUME, "0.25"},
    {MOTECH_CVAR_S_VOICEVOLUME, "1"},
};

/** The software mixer: its plugin table, its volume cvars and its voices. */
struct MoTechSoftMixer {
    MoTechAudioApi api;
    uint32_t rate;
    const MoTechCvar *volume;
    const MoTechCvar *buses[CVAR_COUNT];
    Voice voices[MOTECH_AUDIO_MAX_VOICES];
    MoTechMusic music;
    int next_id;
    bool gameplay_held;
};

bool motech_audio_api_complete(const MoTechAudioApi *a) {
    bool voices = a && a->play_pcm && a->stop_voice;
    bool mixing = voices && a->set_gain && a->mix_frames;
    return mixing && a->set_gameplay_hold;
}

/** Turns a gain from 0 to 1 into Q12, holding a value outside the range or not a number. */
static int64_t to_q12(float v) {
    if (!(v > 0.0f)) {
        return 0;
    }
    if (v > 1.0f) {
        v = 1.0f;
    }
    return (int64_t)lroundf(v * (float)UNITY);
}

/** Returns the playing voice of an id, or nullptr. */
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

/** True when every field of a play request is in range. */
static bool play_valid(const MoTechPlayDesc *d) {
    bool classed = d && motech_audio_pcm_playable(d->pcm) && d->audio_class <= MOTECH_AUDIO_UI;
    return classed && isfinite(d->gain) && isfinite(d->pan);
}

/** Returns a voice that plays nothing, or nullptr. */
static Voice *free_voice(MoTechSoftMixer *m) {
    for (size_t i = 0; i < MOTECH_AUDIO_MAX_VOICES; i++) {
        if (m->voices[i].id == 0) {
            return &m->voices[i];
        }
    }
    return nullptr;
}

/** True for the classes that a gameplay hold silences. */
static bool gameplay_class(uint32_t audio_class) {
    return audio_class == MOTECH_AUDIO_SFX || audio_class == MOTECH_AUDIO_VOICE;
}

/** Holds a pan between full left and full right. */
static float held_pan(float pan) {
    if (pan < -1.0f) {
        return -1.0f;
    }
    return pan > 1.0f ? 1.0f : pan;
}

/** Starts a sound on a free voice and returns its id. */
static int sm_play_pcm(void *self, const MoTechPlayDesc *d) {
    MoTechSoftMixer *m = (MoTechSoftMixer *)self;
    if (!m || !play_valid(d)) {
        return MOTECH_ERR_INVALID;
    }
    bool missed = m->gameplay_held && gameplay_class(d->audio_class) && !d->loop;
    if (missed && m->next_id != INT_MAX) {
        return ++m->next_id; /* over at once: it takes an id and no voice */
    }
    Voice *v = m->next_id == INT_MAX ? nullptr : free_voice(m);
    if (!v) {
        return MOTECH_ERR_FULL;
    }
    float pan = held_pan(d->pan);
    v->pcm = d->pcm;
    v->audio_class = d->audio_class;
    v->gain = to_q12(d->gain);
    v->pan_l = pan > 0.0f ? to_q12(1.0f - pan) : UNITY;
    v->pan_r = pan < 0.0f ? to_q12(1.0f + pan) : UNITY;
    v->loop = d->loop;
    v->pos = 0;
    v->step = ((uint64_t)d->pcm->sample_rate << POSITION_FRACTION_BITS) / m->rate;
    v->id = ++m->next_id;
    return v->id;
}

/** Frees the voice of an id at once. */
static int sm_stop_voice(void *self, int voice) {
    MoTechSoftMixer *m = (MoTechSoftMixer *)self;
    Voice *v = m ? find_voice(m, voice) : nullptr;
    if (!v) {
        return MOTECH_ERR_NOT_FOUND;
    }
    v->id = 0;
    return MOTECH_OK;
}

/** Changes the gain of a playing voice. */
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

/** Holds a mixed sample in the 16 bit range. */
static int16_t clip16(int32_t v) {
    if (v > INT16_MAX) {
        return INT16_MAX;
    }
    return (int16_t)(v < INT16_MIN ? INT16_MIN : v);
}

/** Adds the next frames of one voice to the sum and frees a one shot that ended. */
static void mix_voice(Voice *v, int32_t *acc, size_t frames, int64_t master, const int64_t *bus) {
    int64_t g = v->gain * master / UNITY * bus[v->audio_class] / UNITY;
    int64_t wl = g * v->pan_l / UNITY;
    int64_t wr = g * v->pan_r / UNITY;
    const MoTechPcm *p = v->pcm;
    uint64_t end = (uint64_t)p->frames << POSITION_FRACTION_BITS;
    for (size_t f = 0; f < frames; f++) {
        if (v->pos >= end) {
            if (!v->loop) {
                v->id = 0;
                return;
            }
            v->pos %= end;
        }
        size_t idx = (size_t)(v->pos >> POSITION_FRACTION_BITS);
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

/** The Q12 gain of a volume cvar. A mixer without a registry has none and plays at 1. */
static int64_t volume_gain(const MoTechCvar *cvar) {
    return cvar ? to_q12(cvar->value) : UNITY;
}

/** Holds or releases the gameplay voices. */
static int sm_set_gameplay_hold(void *self, bool held) {
    MoTechSoftMixer *m = (MoTechSoftMixer *)self;
    if (!m) {
        return MOTECH_ERR_INVALID;
    }
    m->gameplay_held = held;
    return MOTECH_OK;
}

/** True when a voice plays in this block. A held one keeps its place. */
static bool mixes(const MoTechSoftMixer *m, const Voice *v) {
    return v->id != 0 && !(m->gameplay_held && gameplay_class(v->audio_class));
}

/** Adds the next frames of the music and keeps the first failure of a live song in status. */
static void add_music(MoTechSoftMixer *m, int32_t *acc, size_t frames, int64_t gain, int *status) {
    int mixed = motech_music_mix(&m->music, acc, frames, (float)gain / (float)UNITY);
    if (mixed < 0 && *status == MOTECH_OK) {
        *status = mixed;
    }
}

/** Writes the next stereo frames of every playing voice. */
static int sm_mix_frames(void *self, int16_t *out, size_t frames) {
    MoTechSoftMixer *m = (MoTechSoftMixer *)self;
    bool no_out = frames > 0 && !out;
    if (!m || frames > (size_t)INT_MAX || no_out) {
        return MOTECH_ERR_INVALID;
    }
    int64_t master = volume_gain(m->volume);
    int64_t bus[CLASS_COUNT];
    for (size_t c = 0; c < CVAR_COUNT; c++) {
        bus[c] = volume_gain(m->buses[c]);
    }
    bus[MOTECH_AUDIO_UI] = bus[MOTECH_AUDIO_SFX];
    int status = MOTECH_OK;
    int32_t acc[MIX_BLOCK_FRAMES * 2u];
    MOTECH_PROFILE_BEGIN(mix_zone, "Audio Mix", MOTECH_PROFILE_TAG_AUDIO, MOTECH_PROFILE_CPU);
    for (size_t done = 0; done < frames;) {
        size_t block = frames - done < MIX_BLOCK_FRAMES ? frames - done : MIX_BLOCK_FRAMES;
        memset(acc, 0, sizeof(acc));
        for (size_t vi = 0; vi < MOTECH_AUDIO_MAX_VOICES; vi++) {
            if (mixes(m, &m->voices[vi])) {
                mix_voice(&m->voices[vi], acc, block, master, bus);
            }
        }
        add_music(m, acc, block, master * bus[MOTECH_AUDIO_MUSIC] / UNITY, &status);
        for (size_t i = 0; i < block * 2u; i++) {
            out[done * 2u + i] = clip16(acc[i]);
        }
        done += block;
    }
    MOTECH_PROFILE_END(mix_zone);
    return status != MOTECH_OK ? status : (int)frames;
}

/** Registers the archived volume cvars of the mixer, or returns false without memory. */
static bool register_volumes(MoTechSoftMixer *m, MoTechCvarRegistry *cvars) {
    m->volume = motech_cvar_register(cvars, MOTECH_CVAR_S_VOLUME, "0.8", MOTECH_CVAR_ARCHIVE);
    bool registered = m->volume != nullptr;
    for (size_t c = 0; c < CVAR_COUNT; c++) {
        m->buses[c] =
            motech_cvar_register(cvars, CLASS_CVARS[c][0], CLASS_CVARS[c][1], MOTECH_CVAR_ARCHIVE);
        registered = registered && m->buses[c] != nullptr;
    }
    return registered;
}

MoTechSoftMixer *motech_soft_mixer_create(uint32_t sample_rate, MoTechCvarRegistry *cvars) {
    if (sample_rate < MIN_RATE_HZ || sample_rate > MAX_RATE_HZ) {
        return nullptr;
    }
    MoTechSoftMixer *m = (MoTechSoftMixer *)calloc(1, sizeof(MoTechSoftMixer));
    if (!m) {
        return nullptr;
    }
    m->rate = sample_rate;
    bool started = motech_music_init(&m->music, sample_rate) == MOTECH_OK;
    bool unregistered = cvars && !register_volumes(m, cvars);
    if (!started || unregistered) {
        free(m);
        return nullptr;
    }
    m->api = (MoTechAudioApi){m,           sm_play_pcm,   sm_stop_voice,
                              sm_set_gain, sm_mix_frames, sm_set_gameplay_hold};
    return m;
}

void motech_soft_mixer_destroy(MoTechSoftMixer *m) {
    free(m);
}

const MoTechAudioApi *motech_soft_mixer_api(const MoTechSoftMixer *m) {
    return m ? &m->api : nullptr;
}

MoTechMusic *motech_soft_mixer_music(MoTechSoftMixer *m) {
    return m ? &m->music : nullptr;
}

size_t motech_soft_mixer_active_voices(const MoTechSoftMixer *m) {
    size_t n = 0;
    for (size_t i = 0; m && i < MOTECH_AUDIO_MAX_VOICES; i++) {
        n += m->voices[i].id != 0;
    }
    return n;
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
        if (!buses[b] || !motech_audio_all_finite(buses[b], frames * 2u)) {
            return false;
        }
    }
    return true;
}

int motech_audio_limit(const float *const *buses, size_t bus_count, float *out, size_t frames,
                       MoTechAudioStats *stats) {
    bool no_out = frames > 0 && !out;
    bool misshapen = !stats || frames > (size_t)INT_MAX || no_out;
    if (misshapen || !buses_valid(buses, bus_count, frames)) {
        return MOTECH_ERR_INVALID;
    }
    for (size_t i = 0; i < frames * 2u; i++) {
        /* A float running sum of huge samples leaves the range and can end with the wrong sign. */
        double wide = 0.0;
        for (size_t b = 0; b < bus_count; b++) {
            count_clipped(&stats->bus_clipped[b], i, buses[b][i]);
            wide += (double)buses[b][i] * (double)MOTECH_AUDIO_BUS_HEADROOM;
        }
        /* Bounded before it narrows, far above full scale so the clamp below still sees it. */
        float sum = (float)fmax(-(double)FLT_MAX, fmin(wide, (double)FLT_MAX));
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
    bool no_block = frames > 0 && !block;
    if (!stats || frames > (size_t)INT_MAX || no_block) {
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
    if (!fade || sample_rate < MIN_RATE_HZ || sample_rate > MAX_RATE_HZ) {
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
            /* In double: a huge sample times the fade position would leave the float range. */
            double mixed = (double)fade->from[ch] * (double)fade->tail;
            if (real) {
                mixed += (double)frame[ch] * (double)fade->rise;
            }
            frame[ch] = (float)(mixed / (double)fade->length);
        }
        fade->last[ch] = frame[ch];
    }
}

int motech_audio_dry_fade_apply(MoTechAudioDryFade *fade, float *block, size_t frames,
                                size_t real_frames) {
    bool no_fade = !fade || fade->length == 0;
    bool no_block = frames > 0 && !block;
    bool misshapen = no_fade || frames > (size_t)INT_MAX || no_block;
    if (misshapen || real_frames > frames || !motech_audio_all_finite(block, real_frames * 2u)) {
        return MOTECH_ERR_INVALID;
    }
    for (size_t f = 0; f < frames; f++) {
        fade_frame(fade, block + f * 2u, f < real_frames);
    }
    return (int)frames;
}

/** Reads a 16 bit little endian number. */
static uint32_t le16(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << BYTE_BITS);
}

/** Reads a 32 bit little endian number. */
static uint32_t le32(const uint8_t *p) {
    return le16(p) | (le16(p + 2) << HALF_WORD_BITS);
}

/** The sample layout that the format chunk of a WAVE file names. */
typedef struct WavFormat {
    uint32_t channels;
    uint32_t rate;
    uint32_t bits; /* 0 until a format chunk was read */
} WavFormat;

/** Reads a format chunk and accepts 8 or 16 bit PCM in mono or stereo. */
static int wav_format(const uint8_t *body, uint32_t len, WavFormat *fmt) {
    if (len < FMT_MIN_BYTES || le16(body) != 1) {
        return MOTECH_ERR_FORMAT;
    }
    uint32_t channels = le16(body + 2);
    uint32_t rate = le32(body + FMT_RATE_OFFSET_BYTES);
    uint32_t bits = le16(body + FMT_DEPTH_OFFSET_BYTES);
    bool bad_channels = channels != 1 && channels != 2;
    bool bad_depth = bits != PCM8_DEPTH_BITS && bits != PCM16_DEPTH_BITS;
    if (bad_channels || bad_depth || rate == 0) {
        return MOTECH_ERR_FORMAT;
    }
    *fmt = (WavFormat){channels, rate, bits};
    return MOTECH_OK;
}

/** Decodes a data chunk into 16 bit samples that the caller releases. */
static int wav_samples(const uint8_t *body, uint32_t len, const WavFormat *fmt, MoTechPcm *out) {
    if (fmt->bits == 0) {
        return MOTECH_ERR_FORMAT;
    }
    size_t width = (size_t)(fmt->bits / BYTE_BITS) * fmt->channels;
    size_t frames = len / width;
    if (frames == 0 || frames >= MOTECH_AUDIO_MAX_PCM_FRAMES) {
        return MOTECH_ERR_FORMAT;
    }
    size_t count = frames * fmt->channels;
    int16_t *samples = (int16_t *)malloc(count * sizeof(int16_t));
    if (!samples) {
        return MOTECH_ERR_NOMEM;
    }
    for (size_t i = 0; i < count; i++) {
        if (fmt->bits == PCM16_DEPTH_BITS) {
            samples[i] = (int16_t)(uint16_t)le16(body + i * 2u);
        } else {
            samples[i] = (int16_t)(((int)body[i] - PCM8_SILENCE_LEVEL) * PCM8_TO_PCM16_RATIO);
        }
    }
    out->samples = samples;
    out->frames = frames;
    out->channels = fmt->channels;
    out->sample_rate = fmt->rate;
    return MOTECH_OK;
}

int motech_audio_wav_load(const void *data, size_t size, MoTechPcm *out) {
    if (!data || !out) {
        return MOTECH_ERR_INVALID;
    }
    memset(out, 0, sizeof(*out));
    const uint8_t *b = (const uint8_t *)data;
    if (size < RIFF_HEADER_BYTES || memcmp(b, "RIFF", RIFF_ID_BYTES) != 0 ||
        memcmp(b + WAVE_ID_OFFSET_BYTES, "WAVE", RIFF_ID_BYTES) != 0) {
        return MOTECH_ERR_FORMAT;
    }
    size_t pos = RIFF_HEADER_BYTES;
    WavFormat fmt = {0};
    while (pos + CHUNK_HEADER_BYTES <= size) {
        uint32_t len = le32(b + pos + CHUNK_LENGTH_OFFSET_BYTES);
        const uint8_t *body = b + pos + CHUNK_HEADER_BYTES;
        size_t room = size - pos - CHUNK_HEADER_BYTES;
        if (len > room) {
            return MOTECH_ERR_FORMAT;
        }
        if (memcmp(b + pos, "data", RIFF_ID_BYTES) == 0) {
            return wav_samples(body, len, &fmt, out);
        }
        if (memcmp(b + pos, "fmt ", RIFF_ID_BYTES) == 0 &&
            wav_format(body, len, &fmt) != MOTECH_OK) {
            return MOTECH_ERR_FORMAT;
        }
        pos += CHUNK_HEADER_BYTES + (size_t)len + (len & 1u);
    }
    return MOTECH_ERR_FORMAT;
}

void motech_pcm_release(MoTechPcm *pcm) {
    if (pcm) {
        free(pcm->samples);
        memset(pcm, 0, sizeof(*pcm));
    }
}
