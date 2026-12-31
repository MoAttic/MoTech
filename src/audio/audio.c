#include "motech/audio.h"

#include <float.h>
#include <limits.h>
#include <math.h>
#include <stdatomic.h>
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
constexpr uint64_t US_PER_SECOND = 1000000;
constexpr float FULL_SCALE = 1.0f;
constexpr float PCM16_SCALE = 32768.0f;
/* A gain this close to 1 is 1, so quiet sound is bit exact again. */
constexpr float UNITY_GAP = 0.001f;

/** One playing sound of the mixer with its gains, its place in the source and its release. */
typedef struct Voice {
    int id; /* 0 when free */
    const MoTechPcm *pcm;
    uint32_t audio_class;
    int64_t gain; /* Q12 */
    int64_t pan_l, pan_r;
    bool loop;
    uint64_t pos;  /* source frame in 32.32 fixed point */
    uint64_t step; /* source frames per output frame, 32.32 */
    uint32_t priority;
    uint32_t release; /* frames of the whole release */
    uint32_t left;    /* frames of it to come */
    bool ending;      /* in its release */
    int32_t last[2];  /* the last frame that it added */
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

/** The Q12 volumes of one mix: the master and each class under it. */
typedef struct Volumes {
    int64_t master;
    int64_t classes[CLASS_COUNT];
} Volumes;

/** The software mixer: its plugin table, its volume cvars and its voices. */
struct MoTechSoftMixer {
    MoTechAudioApi api;
    uint32_t rate;
    const MoTechCvar *volume;
    const MoTechCvar *buses[CVAR_COUNT];
    Voice voices[MOTECH_AUDIO_MAX_VOICES];
    Voice tails[MOTECH_AUDIO_MAX_VOICES]; /* stopped and stolen voices in their release */
    int32_t cut[2];                       /* where the ramp of the tails that were cut started */
    uint32_t cut_left;
    uint32_t cut_frames; /* of the whole ramp */
    MoTechMusic music;
    MoTechAudioLimiter limiter; /* the end of the mix, over its two sides */
    int next_id;
    bool gameplay_held;
    atomic_bool mixing; /* set while a mix_frames call runs */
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

/** Returns a place that plays nothing, or nullptr. */
static Voice *free_voice(Voice *voices) {
    for (size_t i = 0; i < MOTECH_AUDIO_MAX_VOICES; i++) {
        if (voices[i].id == 0) {
            return &voices[i];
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

/** Reads the volume cvars. A mixer without a registry plays at 1. */
static Volumes read_volumes(const MoTechSoftMixer *m) {
    Volumes read = {.master = m->volume ? to_q12(m->volume->value) : UNITY};
    for (size_t c = 0; c < CVAR_COUNT; c++) {
        read.classes[c] = m->buses[c] ? to_q12(m->buses[c]->value) : UNITY;
    }
    read.classes[MOTECH_AUDIO_UI] = read.classes[MOTECH_AUDIO_SFX];
    return read;
}

/** True when a voice plays in this block. A held one keeps its place. */
static bool mixes(const MoTechSoftMixer *m, const Voice *v) {
    return v->id != 0 && !(m->gameplay_held && gameplay_class(v->audio_class));
}

uint32_t motech_audio_release_frames(uint32_t release_us, uint32_t sample_rate) {
    if (sample_rate < MIN_RATE_HZ || sample_rate > MAX_RATE_HZ) {
        return 0;
    }
    uint64_t length = release_us != 0 ? release_us : MOTECH_AUDIO_RELEASE_US;
    return (uint32_t)((length * sample_rate + US_PER_SECOND - 1) / US_PER_SECOND);
}

/** True when the first voice gives way before the second one, their age left aside. */
static bool ranks_below(const MoTechAudioRank *a, const MoTechAudioRank *b) {
    return a->priority != b->priority ? a->priority < b->priority : a->level < b->level;
}

int motech_audio_steal(const MoTechAudioRank *voices, size_t count, const MoTechAudioRank *next) {
    bool counted = voices && count > 0 && count <= (size_t)INT_MAX;
    if (!counted || !next || !isfinite(next->level)) {
        return MOTECH_ERR_INVALID;
    }
    size_t lowest = 0;
    for (size_t i = 0; i < count; i++) {
        if (!isfinite(voices[i].level)) {
            return MOTECH_ERR_INVALID;
        }
        bool above = ranks_below(&voices[lowest], &voices[i]);
        bool older = !above && voices[i].started < voices[lowest].started;
        lowest = older || ranks_below(&voices[i], &voices[lowest]) ? i : lowest;
    }
    return ranks_below(next, &voices[lowest]) ? MOTECH_ERR_FULL : (int)lowest;
}

/** What a voice counts for when one has to give way. */
static MoTechAudioRank voice_rank(const Voice *v, const Volumes *volumes) {
    int64_t gain = v->gain * volumes->classes[v->audio_class] / UNITY;
    if (v->ending) {
        gain = gain * v->left / v->release;
    }
    return (MoTechAudioRank){v->priority, (float)gain / (float)UNITY, (uint64_t)v->id};
}

/** Takes the place of the quietest tail and ramps down what it last added. */
static Voice *cut_tail(MoTechSoftMixer *m, const Volumes *volumes) {
    Voice *quietest = &m->tails[0];
    for (size_t i = 1; i < MOTECH_AUDIO_MAX_VOICES; i++) {
        if (voice_rank(&m->tails[i], volumes).level < voice_rank(quietest, volumes).level) {
            quietest = &m->tails[i];
        }
    }
    if (mixes(m, quietest)) {
        for (size_t ch = 0; ch < 2u; ch++) {
            int64_t rest = (int64_t)m->cut[ch] * m->cut_left / m->cut_frames;
            m->cut[ch] = (int32_t)rest + quietest->last[ch];
        }
        m->cut_left = m->cut_frames;
    }
    return quietest;
}

/** Frees the place of a voice and lets it fade out among the tails. A held one just ends. */
static void release_voice(MoTechSoftMixer *m, Voice *v, const Volumes *volumes) {
    if (mixes(m, v)) {
        Voice *tail = free_voice(m->tails);
        if (!tail) {
            tail = cut_tail(m, volumes);
        }
        *tail = *v;
        tail->ending = true;
        tail->left = tail->release;
    }
    v->id = 0;
}

/** Returns a place for a new voice, a stolen one if need be, or nullptr when it has to give way. */
static Voice *claim_voice(MoTechSoftMixer *m, const Voice *next) {
    Voice *open = free_voice(m->voices);
    if (open) {
        return open;
    }
    const Volumes volumes = read_volumes(m);
    MoTechAudioRank ranks[MOTECH_AUDIO_MAX_VOICES];
    for (size_t i = 0; i < MOTECH_AUDIO_MAX_VOICES; i++) {
        ranks[i] = voice_rank(&m->voices[i], &volumes);
    }
    const MoTechAudioRank rank = voice_rank(next, &volumes);
    int stolen = motech_audio_steal(ranks, MOTECH_AUDIO_MAX_VOICES, &rank);
    if (stolen < 0) {
        return nullptr;
    }
    release_voice(m, &m->voices[stolen], &volumes);
    return &m->voices[stolen];
}

/** Describes a voice at its first frame, still without an id. */
static Voice make_voice(const MoTechSoftMixer *m, const MoTechPlayDesc *d) {
    float pan = held_pan(d->pan);
    Voice v = {.pcm = d->pcm,
               .audio_class = d->audio_class,
               .gain = to_q12(d->gain),
               .pan_l = UNITY,
               .pan_r = UNITY,
               .loop = d->loop,
               .step = ((uint64_t)d->pcm->sample_rate << POSITION_FRACTION_BITS) / m->rate,
               .priority = d->priority,
               .release = motech_audio_release_frames(d->release_us, m->rate)};
    if (pan > 0.0f) {
        v.pan_l = to_q12(1.0f - pan);
    } else {
        v.pan_r = to_q12(1.0f + pan);
    }
    return v;
}

/** Starts a sound on a free or a stolen voice and returns its id. */
static int sm_play_pcm(void *self, const MoTechPlayDesc *d) {
    MoTechSoftMixer *m = (MoTechSoftMixer *)self;
    if (!m || !play_valid(d)) {
        return MOTECH_ERR_INVALID;
    }
    bool missed = m->gameplay_held && gameplay_class(d->audio_class) && !d->loop;
    if (missed && m->next_id != INT_MAX) {
        return ++m->next_id; /* over at once: it takes an id and no voice */
    }
    Voice next = make_voice(m, d);
    Voice *v = m->next_id == INT_MAX ? nullptr : claim_voice(m, &next);
    if (!v) {
        return MOTECH_ERR_FULL;
    }
    next.id = ++m->next_id;
    *v = next;
    return next.id;
}

/** Starts the release of the voice of an id, which is stale from here on. */
static int sm_stop_voice(void *self, int voice) {
    MoTechSoftMixer *m = (MoTechSoftMixer *)self;
    Voice *v = m ? find_voice(m, voice) : nullptr;
    if (!v) {
        return MOTECH_ERR_NOT_FOUND;
    }
    const Volumes volumes = read_volumes(m);
    release_voice(m, v, &volumes);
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

/** Holds a sample in the 16 bit range. */
static int16_t clip16(int32_t v) {
    if (v > INT16_MAX) {
        return INT16_MAX;
    }
    return (int16_t)(v < INT16_MIN ? INT16_MIN : v);
}

/** Adds the frame that a voice plays now to the sum, at what is left of its release. */
static void add_frame(Voice *v, const int64_t *weights, int32_t *acc) {
    const MoTechPcm *p = v->pcm;
    size_t at = (size_t)(v->pos >> POSITION_FRACTION_BITS) * p->channels;
    const int64_t sides[2] = {p->samples[at], p->samples[at + p->channels - 1u]};
    for (size_t ch = 0; ch < 2u; ch++) {
        int64_t sample = sides[ch] * weights[ch] / UNITY;
        if (v->ending) {
            sample = sample * v->left / v->release;
        }
        v->last[ch] = (int32_t)sample;
        acc[ch] += v->last[ch];
    }
    v->pos += v->step;
}

/** Tells whether a voice is over: past the end of its release or of a one shot. */
static bool voice_over(const Voice *v, uint64_t end) {
    bool released = v->ending && v->left == 0;
    bool played = !v->loop && v->pos >= end;
    return released || played;
}

/** Adds the next frames of one voice to the sum and frees it when it is over. */
static void mix_voice(Voice *v, int32_t *acc, size_t frames, const Volumes *volumes) {
    int64_t g = v->gain * volumes->master / UNITY * volumes->classes[v->audio_class] / UNITY;
    const int64_t weights[2] = {g * v->pan_l / UNITY, g * v->pan_r / UNITY};
    uint64_t end = (uint64_t)v->pcm->frames << POSITION_FRACTION_BITS;
    for (size_t f = 0; f < frames && !voice_over(v, end); f++) {
        if (v->pos >= end) {
            v->pos %= end;
        }
        v->left -= v->ending ? 1u : 0u;
        add_frame(v, weights, acc + f * 2u);
    }
    if (voice_over(v, end)) {
        v->id = 0;
    }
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

/** Adds the next frames of every voice, of those in their release and of the ramp of the cut. */
static void add_voices(MoTechSoftMixer *m, int32_t *acc, size_t frames, const Volumes *volumes) {
    for (size_t vi = 0; vi < MOTECH_AUDIO_MAX_VOICES; vi++) {
        if (mixes(m, &m->voices[vi])) {
            mix_voice(&m->voices[vi], acc, frames, volumes);
        }
        if (mixes(m, &m->tails[vi])) {
            mix_voice(&m->tails[vi], acc, frames, volumes);
        }
    }
    for (size_t f = 0; f < frames && m->cut_left > 0; f++) {
        m->cut_left--;
        for (size_t ch = 0; ch < 2u; ch++) {
            acc[f * 2u + ch] += (int32_t)((int64_t)m->cut[ch] * m->cut_left / m->cut_frames);
        }
    }
}

/** Adds the next frames of the music and keeps the first failure of a live song in status. */
static void add_music(MoTechSoftMixer *m, int32_t *acc, size_t frames, int64_t gain, int *status) {
    int mixed = motech_music_mix(&m->music, acc, frames, (float)gain / (float)UNITY);
    if (mixed < 0 && *status == MOTECH_OK) {
        *status = mixed;
    }
}

/** Turns one block of the sum into 16 bit through the limiter, as its single bus. */
static int limit_block(MoTechSoftMixer *m, const int32_t *acc, int16_t *out, size_t frames) {
    float bus[MIX_BLOCK_FRAMES * 2u];
    for (size_t i = 0; i < frames * 2u; i++) {
        bus[i] = (float)acc[i] / PCM16_SCALE; /* exact: every voice at full scale is below 2^24 */
    }
    const float *const buses[] = {bus};
    const MoTechAudioMix mix = {buses, 1, bus, frames};
    MoTechAudioStats stats = {0};
    int limited = motech_audio_limit(&m->limiter, &mix, &stats);
    return limited < 0 ? limited : motech_audio_to_pcm16(bus, out, frames * 2u);
}

/** Mixes the frames of one call that has the mixer to itself. */
static int mix_blocks(MoTechSoftMixer *m, int16_t *out, size_t frames) {
    const Volumes volumes = read_volumes(m);
    int64_t music = volumes.master * volumes.classes[MOTECH_AUDIO_MUSIC] / UNITY;
    int status = MOTECH_OK;
    int32_t acc[MIX_BLOCK_FRAMES * 2u];
    MOTECH_PROFILE_BEGIN(mix_zone, "Audio Mix", MOTECH_PROFILE_TAG_AUDIO, MOTECH_PROFILE_CPU);
    for (size_t done = 0; done < frames;) {
        size_t block = frames - done < MIX_BLOCK_FRAMES ? frames - done : MIX_BLOCK_FRAMES;
        memset(acc, 0, sizeof(acc));
        add_voices(m, acc, block, &volumes);
        add_music(m, acc, block, music, &status);
        int written = limit_block(m, acc, out + done * 2u, block);
        status = written < 0 ? written : status;
        done += block;
    }
    MOTECH_PROFILE_END(mix_zone);
    return status != MOTECH_OK ? status : (int)frames;
}

/** Writes the next stereo frames of every playing voice, for one driver at a time. */
static int sm_mix_frames(void *self, int16_t *out, size_t frames) {
    MoTechSoftMixer *m = (MoTechSoftMixer *)self;
    bool no_out = frames > 0 && !out;
    if (!m || frames > (size_t)INT_MAX || no_out) {
        return MOTECH_ERR_INVALID;
    }
    if (atomic_exchange_explicit(&m->mixing, true, memory_order_acquire)) {
        return MOTECH_ERR_CONTRACT;
    }
    int status = mix_blocks(m, out, frames);
    atomic_store_explicit(&m->mixing, false, memory_order_release);
    return status;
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

MoTechSoftMixer *motech_soft_mixer_create(uint32_t sample_rate, MoTechCvarRegistry *cvars,
                                          float ceiling) {
    if (sample_rate < MIN_RATE_HZ || sample_rate > MAX_RATE_HZ) {
        return nullptr;
    }
    MoTechSoftMixer *m = (MoTechSoftMixer *)calloc(1, sizeof(MoTechSoftMixer));
    if (!m) {
        return nullptr;
    }
    m->rate = sample_rate;
    m->cut_frames = motech_audio_release_frames(MOTECH_AUDIO_RELEASE_US, sample_rate);
    const MoTechAudioLimiterDesc end = {
        .channels = 2, .sample_rate = sample_rate, .ceiling = ceiling, .bus_gain = 1.0f};
    bool started = motech_music_init(&m->music, sample_rate) == MOTECH_OK &&
                   motech_audio_limiter_init(&m->limiter, &end) == MOTECH_OK;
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

/** True for a level or gain above 0 and at most 1. False for a value that is no number. */
static bool within_unity(float value) {
    return value > 0.0f && value <= FULL_SCALE;
}

int motech_audio_limiter_init(MoTechAudioLimiter *limiter, const MoTechAudioLimiterDesc *desc) {
    if (!limiter || !desc) {
        return MOTECH_ERR_INVALID;
    }
    bool shaped = desc->channels > 0 && desc->channels <= MOTECH_AUDIO_MAX_CHANNELS;
    bool rated = desc->sample_rate >= MIN_RATE_HZ && desc->sample_rate <= MAX_RATE_HZ;
    bool levelled = within_unity(desc->ceiling) && within_unity(desc->bus_gain);
    if (!shaped || !rated || !levelled) {
        return MOTECH_ERR_INVALID;
    }
    float back =
        (float)desc->sample_rate * (float)MOTECH_AUDIO_LIMIT_RECOVER_MS / (float)MS_PER_SECOND;
    *limiter =
        (MoTechAudioLimiter){.channels = desc->channels,
                             .hold = desc->sample_rate * MOTECH_AUDIO_LIMIT_HOLD_MS / MS_PER_SECOND,
                             .recover = 1.0f / back,
                             .gain = 1.0f,
                             .ceiling = desc->ceiling,
                             .bus_gain = desc->bus_gain};
    return MOTECH_OK;
}

/** Counts a sample on its channel when it is beyond full scale. */
static void count_clipped(MoTechAudioChannels *counts, size_t channel, float sample) {
    counts->channel[channel] += fabsf(sample) > FULL_SCALE ? 1u : 0u;
}

/** True when the limiter can serve every bus without a null or a non finite sample. */
static bool mix_valid(const MoTechAudioMix *mix, size_t channels) {
    bool counted = mix->bus_count > 0 && mix->bus_count <= MOTECH_AUDIO_MAX_BUSES;
    bool placed = mix->frames == 0 || mix->out;
    if (!mix->buses || !counted || !placed) {
        return false;
    }
    for (size_t b = 0; b < mix->bus_count; b++) {
        if (!mix->buses[b] || !motech_audio_all_finite(mix->buses[b], mix->frames * channels)) {
            return false;
        }
    }
    return true;
}

/** Sums one sample of every bus, each at the bus gain. */
static float sum_buses(const MoTechAudioMix *mix, size_t at, size_t channel, float bus_gain,
                       MoTechAudioStats *stats) {
    /* A float running sum of huge samples leaves the range and can end with the wrong sign. */
    double wide = -0.0; /* the one start that keeps the sign of a sum of -0 */
    for (size_t b = 0; b < mix->bus_count; b++) {
        count_clipped(&stats->bus_clipped[b], channel, mix->buses[b][at]);
        wide += (double)mix->buses[b][at] * (double)bus_gain;
    }
    /* Bounded before it narrows, far above full scale, so the limiter still sees it. */
    return (float)fmax(-(double)FLT_MAX, fmin(wide, (double)FLT_MAX));
}

/** Moves the gain for a frame whose loudest channel stands at a peak. */
static void follow_peak(MoTechAudioLimiter *l, float peak) {
    float need = peak > l->ceiling ? l->ceiling / peak : 1.0f;
    if (need < 1.0f && need <= l->gain) {
        l->gain = need;
        l->hold_left = l->hold;
    } else if (l->hold_left > 0) {
        l->hold_left--;
    } else {
        float back = l->gain + (1.0f - l->gain) * l->recover;
        l->gain = 1.0f - back < UNITY_GAP ? need : fminf(need, back);
    }
}

/** Writes one frame of the sum under the gain that its loudest channel needs. */
static void limit_frame(MoTechAudioLimiter *l, const float *sum, float *out,
                        MoTechAudioStats *stats) {
    float peak = 0.0f;
    for (size_t ch = 0; ch < l->channels; ch++) {
        peak = fmaxf(peak, fabsf(sum[ch]));
        stats->limiter_touches += fabsf(sum[ch]) > l->ceiling ? 1u : 0u;
    }
    stats->sum_peak = fmaxf(stats->sum_peak, peak);
    follow_peak(l, peak);
    for (size_t ch = 0; ch < l->channels; ch++) {
        /* The product can round to one step above the ceiling. */
        float held = fminf(fabsf(sum[ch] * l->gain), l->ceiling);
        out[ch] = copysignf(held, sum[ch]);
        count_clipped(&stats->mix_clipped, ch, out[ch]);
    }
}

int motech_audio_limit(MoTechAudioLimiter *limiter, const MoTechAudioMix *mix,
                       MoTechAudioStats *stats) {
    bool started = limiter && limiter->channels > 0;
    bool given = mix && stats && mix->frames <= (size_t)INT_MAX;
    if (!started || !given || !mix_valid(mix, limiter->channels)) {
        return MOTECH_ERR_INVALID;
    }
    for (size_t f = 0; f < mix->frames; f++) {
        float sum[MOTECH_AUDIO_MAX_CHANNELS];
        size_t at = f * limiter->channels;
        for (size_t ch = 0; ch < limiter->channels; ch++) {
            sum[ch] = sum_buses(mix, at + ch, ch, limiter->bus_gain, stats);
        }
        limit_frame(limiter, sum, mix->out + at, stats);
    }
    return (int)mix->frames;
}

int motech_audio_to_pcm16(const float *mix, int16_t *out, size_t samples) {
    bool given = mix && out;
    bool placed = samples == 0 || given;
    if (!placed || samples > (size_t)INT_MAX || !motech_audio_all_finite(mix, samples)) {
        return MOTECH_ERR_INVALID;
    }
    for (size_t i = 0; i < samples; i++) {
        float held = fmaxf(-FULL_SCALE, fminf(mix[i], FULL_SCALE));
        out[i] = clip16((int32_t)lroundf(held * PCM16_SCALE));
    }
    return (int)samples;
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
