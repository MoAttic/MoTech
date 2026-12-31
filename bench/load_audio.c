#include <stdlib.h>

#include "bench.h"
#include "motech/audio.h"

/* The sound of one picture at 60 Hz: the mixer with every voice taken, and the end of a mix with
 * four loud buses, the limiter and the step to 16 bit. */

enum : uint32_t {
    RATE = 48000,
    FRAMES = RATE / 60,
    SIDES = 2,
    SOURCE_RATE = 44100,
    SOURCE_FRAMES = 8192,
    BUSES = 4
};

typedef struct Sound {
    MoTechSoftMixer *mixer;
    MoTechPcm pcm;
    int16_t source[SOURCE_FRAMES];
    MoTechAudioLimiter limiter;
    MoTechAudioStats stats;
    float bus[BUSES][(size_t)FRAMES * SIDES];
    float mix[(size_t)FRAMES * SIDES];
    int16_t out[(size_t)FRAMES * SIDES];
    uint64_t digest;
} Sound;

static void close_sound(void *state) {
    Sound *s = state;
    motech_soft_mixer_destroy(s->mixer);
    free(s);
}

/** Plays a loop on every voice of the mixer. */
static bool fill_voices(Sound *s) {
    s->mixer = motech_soft_mixer_create(RATE, nullptr, MOTECH_AUDIO_CEILING);
    if (!s->mixer) {
        return false;
    }
    s->pcm = (MoTechPcm){s->source, SOURCE_FRAMES, 1, SOURCE_RATE};
    const MoTechAudioApi *api = motech_soft_mixer_api(s->mixer);
    bool good = true;
    for (size_t i = 0; good && i < MOTECH_AUDIO_MAX_VOICES; i++) {
        const MoTechPlayDesc desc = {.pcm = &s->pcm,
                                     .audio_class = (uint32_t)(i % 3),
                                     .gain = 0.1f,
                                     .pan = (float)i / 16.0f - 1.0f,
                                     .loop = true};
        good = api->play_pcm(api->self, &desc) > 0;
    }
    return good;
}

static void *open_sound(const BenchLoad *) {
    Sound *s = calloc(1, sizeof *s);
    if (!s) {
        return nullptr;
    }
    uint32_t seed = 7;
    s->digest = BENCH_DIGEST;
    for (size_t i = 0; i < SOURCE_FRAMES; i++) {
        s->source[i] = (int16_t)((int32_t)(bench_next(&seed) % 40000u) - 20000);
    }
    for (size_t i = 0; i < (size_t)BUSES * FRAMES * SIDES; i++) {
        const uint32_t drawn = bench_next(&seed);
        const float noise = (float)drawn / 8388608.0f - 1.0f;
        s->bus[i % BUSES][i / BUSES] = noise * 1.5f;
    }
    const MoTechAudioLimiterDesc end = {
        .channels = SIDES, .sample_rate = RATE, .ceiling = MOTECH_AUDIO_CEILING, .bus_gain = 0.5f};
    if (!fill_voices(s) || motech_audio_limiter_init(&s->limiter, &end) != MOTECH_OK) {
        close_sound(s);
        return nullptr;
    }
    return s;
}

static bool mix_voices(void *state, uint32_t) {
    Sound *s = state;
    const MoTechAudioApi *api = motech_soft_mixer_api(s->mixer);
    const bool good = api->mix_frames(api->self, s->out, FRAMES) == (int)FRAMES;
    s->digest = bench_mix(s->digest, s->out, 64);
    return good;
}

static bool limit_buses(void *state, uint32_t) {
    Sound *s = state;
    const float *const buses[BUSES] = {s->bus[0], s->bus[1], s->bus[2], s->bus[3]};
    const MoTechAudioMix mix = {buses, BUSES, s->mix, FRAMES};
    const bool good = motech_audio_limit(&s->limiter, &mix, &s->stats) == (int)FRAMES &&
                      motech_audio_to_pcm16(s->mix, s->out, (size_t)FRAMES * SIDES) >= 0;
    s->digest = bench_mix(s->digest, s->out, 64);
    return good;
}

static bool finish_voices(void *state, BenchFacts *facts) {
    const Sound *s = state;
    *facts = (BenchFacts){
        .digest = bench_mix(s->digest, s->out, sizeof s->out),
        .counters = {{"voices", motech_soft_mixer_active_voices(s->mixer)}, {"frames", FRAMES}}};
    return true;
}

static bool finish_buses(void *state, BenchFacts *facts) {
    const Sound *s = state;
    *facts = (BenchFacts){.digest = bench_mix(s->digest, s->out, sizeof s->out),
                          .counters = {{"buses", BUSES}, {"frames", FRAMES}}};
    return s->stats.limiter_touches > 0; /* the limiter had work */
}

static const BenchLoad LOADS[] = {{.name = "audio.mixer",
                                   .threads = 1,
                                   .steps = 200,
                                   .rounds = 40,
                                   .smoke_steps = 4,
                                   .open = open_sound,
                                   .step = mix_voices,
                                   .finish = finish_voices,
                                   .close = close_sound},
                                  {.name = "audio.limiter",
                                   .threads = 1,
                                   .steps = 200,
                                   .rounds = 40,
                                   .smoke_steps = 4,
                                   .open = open_sound,
                                   .step = limit_buses,
                                   .finish = finish_buses,
                                   .close = close_sound}};

const BenchGroup BENCH_AUDIO = {"audio", LOADS, sizeof LOADS / sizeof LOADS[0]};
