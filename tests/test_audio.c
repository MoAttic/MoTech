#include <float.h>
#include <limits.h>

#include "check.h"
#include "motech/audio.h"
#include "motech/conformance.h"
#include "test_cvars.h"

static MoTechCvarRegistry *g_cvars;
static MoTechSoftMixer *g_mixer;
static const MoTechAudioApi *g_api;

static void fresh(uint32_t rate, const char *volume, const char *music) {
    motech_soft_mixer_destroy(g_mixer);
    motech_cvar_registry_destroy(g_cvars);
    g_cvars = motech_cvar_registry_create();
    g_mixer = motech_soft_mixer_create(rate, g_cvars);
    g_api = motech_soft_mixer_api(g_mixer);
    CHECK_EQ(motech_cvar_set(g_cvars, MOTECH_CVAR_S_VOLUME, volume), MOTECH_OK);
    CHECK_EQ(motech_cvar_set(g_cvars, MOTECH_CVAR_S_MUSICVOLUME, music), MOTECH_OK);
}

static int play(const MoTechPcm *pcm, uint32_t cls, float gain, float pan, bool loop) {
    MoTechPlayDesc d = {pcm, cls, gain, pan, loop};
    return g_api->play_pcm(g_api->self, &d);
}

static void mix(int16_t *out, size_t frames) {
    CHECK_EQ(g_api->mix_frames(g_api->self, out, frames), (int)frames);
}

static void test_cvars(void) {
    fresh(8000, "1", "1");
    motech_cvar_registry_destroy(g_cvars);
    motech_soft_mixer_destroy(g_mixer);
    g_cvars = motech_cvar_registry_create();
    g_mixer = motech_soft_mixer_create(48000, g_cvars);
    g_api = motech_soft_mixer_api(g_mixer);
    const MoTechCvar *vol = motech_cvar_find(g_cvars, "s_volume");
    const MoTechCvar *mus = motech_cvar_find(g_cvars, "s_musicvolume");
    CHECK(vol != nullptr && mus != nullptr);
    if (vol == nullptr || mus == nullptr) {
        return;
    }
    CHECK_STR(vol->string, "0.8");
    CHECK_STR(mus->string, "0.25");
    CHECK(vol->flags & MOTECH_CVAR_ARCHIVE);
    CHECK(mus->flags & MOTECH_CVAR_ARCHIVE);
    CHECK(motech_audio_api_complete(g_api));

    /* bad rates, no registry means full volume */
    CHECK(motech_soft_mixer_create(100, g_cvars) == nullptr);
    CHECK(motech_soft_mixer_create(500000, g_cvars) == nullptr);
    CHECK(motech_soft_mixer_api(nullptr) == nullptr);
    MoTechSoftMixer *bare = motech_soft_mixer_create(8000, nullptr);
    int16_t one[] = {1000};
    MoTechPcm pcm = {one, 1, 1, 8000};
    MoTechPlayDesc d = {&pcm, MOTECH_AUDIO_MUSIC, 1.0f, 0.0f, false};
    const MoTechAudioApi *bare_api = motech_soft_mixer_api(bare);
    int16_t out[2];
    CHECK(bare_api->play_pcm(bare_api->self, &d) > 0);
    CHECK_EQ(bare_api->mix_frames(bare_api->self, out, 1), 1);
    CHECK_EQ(out[0], 1000);
    motech_soft_mixer_destroy(bare);
}

static void test_mixing_math(void) {
    int16_t tone[] = {1000, -2000, 3000, 4000};
    MoTechPcm mono = {tone, 4, 1, 8000};
    int16_t out[16];

    fresh(8000, "1", "1");
    CHECK(play(&mono, MOTECH_AUDIO_SFX, 1.0f, 0.0f, false) > 0);
    CHECK_EQ(motech_soft_mixer_active_voices(g_mixer), 1u);
    mix(out, 6);
    const int16_t expect[] = {1000, 1000, -2000, -2000, 3000, 3000, 4000, 4000, 0, 0, 0, 0};
    CHECK_EQ(memcmp(out, expect, sizeof(expect)), 0);
    CHECK_EQ(motech_soft_mixer_active_voices(g_mixer), 0u);

    /* voice gain, master volume and music volume multiply */
    CHECK(play(&mono, MOTECH_AUDIO_SFX, 0.5f, 0.0f, false) > 0);
    mix(out, 2);
    CHECK_EQ(out[0], 500);
    CHECK_EQ(out[2], -1000);
    fresh(8000, "0.5", "1");
    CHECK(play(&mono, MOTECH_AUDIO_SFX, 1.0f, 0.0f, false) > 0);
    mix(out, 1);
    CHECK_EQ(out[0], 500);
    fresh(8000, "1", "0.5");
    CHECK(play(&mono, MOTECH_AUDIO_MUSIC, 1.0f, 0.0f, false) > 0);
    CHECK(play(&mono, MOTECH_AUDIO_SFX, 1.0f, 0.0f, false) > 0);
    mix(out, 1);
    CHECK_EQ(out[0], 1500); /* music 500 plus sfx 1000: music volume spares sfx */
    fresh(8000, "0", "1");
    CHECK(play(&mono, MOTECH_AUDIO_MUSIC, 1.0f, 0.0f, false) > 0);
    mix(out, 4);
    for (int i = 0; i < 8; i++) {
        CHECK_EQ(out[i], 0);
    }

    /* a cvar change is heard at the next mix */
    fresh(8000, "1", "1");
    int16_t loop_tone[] = {1000};
    MoTechPcm hold = {loop_tone, 1, 1, 8000};
    CHECK(play(&hold, MOTECH_AUDIO_SFX, 1.0f, 0.0f, true) > 0);
    mix(out, 1);
    CHECK_EQ(out[0], 1000);
    CHECK_EQ(motech_cvar_set(g_cvars, "s_volume", "0.5"), MOTECH_OK);
    mix(out, 1);
    CHECK_EQ(out[0], 500);

    /* pan: right halves the left side, gain above 1 and below 0 clamp */
    fresh(8000, "1", "1");
    CHECK(play(&hold, MOTECH_AUDIO_SFX, 1.0f, 0.5f, true) > 0);
    CHECK(play(&hold, MOTECH_AUDIO_SFX, 7.0f, 0.0f, false) > 0);
    CHECK(play(&hold, MOTECH_AUDIO_SFX, -1.0f, 0.0f, false) > 0);
    mix(out, 1);
    CHECK_EQ(out[0], 500 + 1000);
    CHECK_EQ(out[1], 1000 + 1000);
    fresh(8000, "1", "1");
    CHECK(play(&hold, MOTECH_AUDIO_SFX, 1.0f, -9.0f, true) > 0);
    mix(out, 1);
    CHECK_EQ(out[0], 1000);
    CHECK_EQ(out[1], 0);

    /* stereo sources keep their sides */
    int16_t pairs[] = {100, -100, 200, -200};
    MoTechPcm stereo = {pairs, 2, 2, 8000};
    fresh(8000, "1", "1");
    CHECK(play(&stereo, MOTECH_AUDIO_SFX, 1.0f, 0.0f, false) > 0);
    mix(out, 2);
    CHECK_EQ(out[0], 100);
    CHECK_EQ(out[1], -100);
    CHECK_EQ(out[2], 200);
    CHECK_EQ(out[3], -200);

    /* the sum clips to 16 bit */
    int16_t loud[] = {30000};
    int16_t quiet[] = {-30000};
    MoTechPcm hi = {loud, 1, 1, 8000};
    MoTechPcm lo = {quiet, 1, 1, 8000};
    fresh(8000, "1", "1");
    CHECK(play(&hi, MOTECH_AUDIO_SFX, 1.0f, 0.0f, true) > 0);
    CHECK(play(&hi, MOTECH_AUDIO_SFX, 1.0f, 0.0f, true) > 0);
    mix(out, 1);
    CHECK_EQ(out[0], 32767);
    fresh(8000, "1", "1");
    CHECK(play(&lo, MOTECH_AUDIO_SFX, 1.0f, 0.0f, true) > 0);
    CHECK(play(&lo, MOTECH_AUDIO_SFX, 1.0f, 0.0f, true) > 0);
    mix(out, 1);
    CHECK_EQ(out[0], -32768);
}

static void test_resampling_and_loop(void) {
    int16_t out[32];
    int16_t two[] = {100, 200};
    MoTechPcm slow = {two, 2, 1, 4000};
    fresh(8000, "1", "1");
    CHECK(play(&slow, MOTECH_AUDIO_SFX, 1.0f, 0.0f, false) > 0);
    mix(out, 5);
    const int16_t up[] = {100, 100, 100, 100, 200, 200, 200, 200, 0, 0};
    CHECK_EQ(memcmp(out, up, sizeof(up)), 0);

    int16_t four[] = {1, 2, 3, 4};
    MoTechPcm fast = {four, 4, 1, 16000};
    fresh(8000, "1", "1");
    CHECK(play(&fast, MOTECH_AUDIO_SFX, 1.0f, 0.0f, false) > 0);
    mix(out, 3);
    const int16_t down[] = {1, 1, 3, 3, 0, 0};
    CHECK_EQ(memcmp(out, down, sizeof(down)), 0);

    int16_t three[] = {1000, 2000, 3000};
    MoTechPcm cycle = {three, 3, 1, 8000};
    fresh(8000, "1", "1");
    int id = play(&cycle, MOTECH_AUDIO_SFX, 1.0f, 0.0f, true);
    CHECK(id > 0);
    mix(out, 7);
    const int16_t loop[] = {1000, 1000, 2000, 2000, 3000, 3000, 1000,
                            1000, 2000, 2000, 3000, 3000, 1000, 1000};
    CHECK_EQ(memcmp(out, loop, sizeof(loop)), 0);
    CHECK_EQ(motech_soft_mixer_active_voices(g_mixer), 1u);

    /* chunked mixing equals one big mix */
    int16_t big[64], parts[64];
    fresh(8000, "1", "1");
    CHECK(play(&cycle, MOTECH_AUDIO_SFX, 1.0f, 0.0f, true) > 0);
    mix(big, 32);
    fresh(8000, "1", "1");
    CHECK(play(&cycle, MOTECH_AUDIO_SFX, 1.0f, 0.0f, true) > 0);
    mix(parts, 5);
    mix(parts + 10, 27);
    CHECK_EQ(memcmp(big, parts, sizeof(big)), 0);
}

static void test_voices(void) {
    int16_t tone[] = {500};
    MoTechPcm pcm = {tone, 1, 1, 8000};
    int16_t out[8];
    fresh(8000, "1", "1");
    int ids[MOTECH_AUDIO_MAX_VOICES];
    for (size_t i = 0; i < MOTECH_AUDIO_MAX_VOICES; i++) {
        ids[i] = play(&pcm, MOTECH_AUDIO_SFX, 1.0f, 0.0f, true);
        CHECK(ids[i] > 0);
    }
    CHECK_EQ(play(&pcm, MOTECH_AUDIO_SFX, 1.0f, 0.0f, true), MOTECH_ERR_FULL);
    CHECK_EQ(motech_soft_mixer_active_voices(g_mixer), MOTECH_AUDIO_MAX_VOICES);
    CHECK_EQ(g_api->stop_voice(g_api->self, ids[3]), MOTECH_OK);
    int again = play(&pcm, MOTECH_AUDIO_SFX, 1.0f, 0.0f, true);
    CHECK(again > ids[MOTECH_AUDIO_MAX_VOICES - 1]); /* a freed slot gets a new id */
    CHECK_EQ(g_api->stop_voice(g_api->self, ids[3]), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(g_api->set_gain(g_api->self, ids[3], 1.0f), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(g_api->set_gain(g_api->self, again, NAN), MOTECH_ERR_INVALID);
    CHECK_EQ(g_api->set_gain(g_api->self, again, 0.0f), MOTECH_OK);
    CHECK_EQ(g_api->stop_voice(g_api->self, -4), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(g_api->stop_voice(g_api->self, 0), MOTECH_ERR_NOT_FOUND);

    /* bad descriptions and bad output buffers */
    int16_t samples[2] = {0, 0};
    MoTechPcm no_samples = {nullptr, 1, 1, 8000};
    MoTechPcm no_frames = {samples, 0, 1, 8000};
    MoTechPcm three_channels = {samples, 1, 3, 8000};
    MoTechPcm no_rate = {samples, 1, 1, 0};
    CHECK(play(&no_samples, MOTECH_AUDIO_SFX, 1, 0, false) < 0);
    CHECK(play(&no_frames, MOTECH_AUDIO_SFX, 1, 0, false) < 0);
    CHECK(play(&three_channels, MOTECH_AUDIO_SFX, 1, 0, false) < 0);
    CHECK(play(&no_rate, MOTECH_AUDIO_SFX, 1, 0, false) < 0);
    CHECK(play(&pcm, 9, 1, 0, false) < 0);
    CHECK(play(&pcm, MOTECH_AUDIO_SFX, NAN, 0, false) < 0);
    CHECK(play(nullptr, MOTECH_AUDIO_SFX, 1, 0, false) < 0);
    CHECK_EQ(g_api->play_pcm(g_api->self, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(g_api->mix_frames(g_api->self, nullptr, 4), MOTECH_ERR_INVALID);
    CHECK_EQ(g_api->mix_frames(g_api->self, out, 0), 0);
}

static uint32_t lcg(uint32_t *s) {
    *s = *s * 1664525u + 1013904223u;
    return *s >> 8;
}

static void test_determinism(void) {
    static int16_t noise[3000];
    static int16_t stereo[2 * 1500];
    uint32_t seed = 7;
    for (size_t i = 0; i < 3000; i++) {
        noise[i] = (int16_t)((int)(lcg(&seed) % 40000u) - 20000);
    }
    for (size_t i = 0; i < 3000; i++) {
        stereo[i] = (int16_t)((int)(lcg(&seed) % 40000u) - 20000);
    }
    MoTechPcm a = {noise, 3000, 1, 22050};
    MoTechPcm b = {stereo, 1500, 2, 44100};
    static int16_t first[2 * 4000], second[2 * 4000];
    for (int round = 0; round < 2; round++) {
        fresh(48000, "0.7", "0.3");
        CHECK(play(&a, MOTECH_AUDIO_SFX, 0.9f, -0.3f, true) > 0);
        CHECK(play(&b, MOTECH_AUDIO_MUSIC, 0.6f, 0.4f, false) > 0);
        int16_t *dst = round ? second : first;
        mix(dst, 1000);
        mix(dst + 2000, 3000);
    }
    CHECK_EQ(memcmp(first, second, sizeof(first)), 0);
    /* pinned: the mixer is integer only, so every compiler must give these bytes */
    uint64_t h = 0xcbf29ce484222325ull;
    const uint8_t *bytes = (const uint8_t *)first;
    for (size_t i = 0; i < (size_t)2 * 4000 * sizeof(int16_t); i++) {
        h ^= bytes[i];
        h *= 0x100000001b3ull;
    }
    CHECK_EQ(h, 0x3b72f72eb7c02e92ull);
}

/* WAV loader. */

static void put_tag(uint8_t *p, char a, char b, char c, char d) {
    p[0] = (uint8_t)a;
    p[1] = (uint8_t)b;
    p[2] = (uint8_t)c;
    p[3] = (uint8_t)d;
}

static size_t put32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
    return 4;
}

static size_t put16(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    return 2;
}

/* Builds a WAV. `odd` adds an odd sized LIST chunk before the data to test padding. */
static size_t make_wav(uint8_t *w, uint32_t tag, uint32_t channels, uint32_t rate, uint32_t bits,
                       const uint8_t *data, uint32_t len, bool odd) {
    size_t n = 0;
    memcpy(w + n, "RIFF", 4);
    n += 4;
    n += put32(w + n, 0); /* patched below */
    memcpy(w + n, "WAVEfmt ", 8);
    n += 8;
    n += put32(w + n, 16);
    n += put16(w + n, tag);
    n += put16(w + n, channels);
    n += put32(w + n, rate);
    n += put32(w + n, rate * channels * bits / 8);
    n += put16(w + n, channels * bits / 8);
    n += put16(w + n, bits);
    if (odd) {
        memcpy(w + n, "LIST", 4);
        n += 4;
        n += put32(w + n, 3);
        memcpy(w + n, "abc", 3);
        n += 3;
        w[n++] = 0; /* pad byte */
    }
    memcpy(w + n, "data", 4);
    n += 4;
    n += put32(w + n, len);
    memcpy(w + n, data, len);
    n += len;
    put32(w + 4, (uint32_t)n - 8u);
    return n;
}

static void test_wav(void) {
    uint8_t wav[256];
    MoTechPcm pcm;
    const uint8_t s16[] = {0xe8, 0x03, 0x18, 0xfc,
                           0xff, 0x7f, 0x00, 0x80}; /* 1000 -1000 32767 -32768 */
    size_t n = make_wav(wav, 1, 1, 22050, 16, s16, sizeof(s16), true);
    CHECK_EQ(motech_audio_wav_load(wav, n, &pcm), MOTECH_OK);
    CHECK_EQ(pcm.frames, 4u);
    CHECK_EQ(pcm.channels, 1u);
    CHECK_EQ(pcm.sample_rate, 22050u);
    CHECK_EQ(pcm.samples[0], 1000);
    CHECK_EQ(pcm.samples[1], -1000);
    CHECK_EQ(pcm.samples[2], 32767);
    CHECK_EQ(pcm.samples[3], -32768);
    motech_pcm_release(&pcm);
    CHECK(pcm.samples == nullptr);
    motech_pcm_release(&pcm);
    motech_pcm_release(nullptr);

    /* 8 bit stereo is unsigned and widens to 16 bit */
    const uint8_t u8[] = {128, 255, 0, 128};
    n = make_wav(wav, 1, 2, 8000, 8, u8, sizeof(u8), false);
    CHECK_EQ(motech_audio_wav_load(wav, n, &pcm), MOTECH_OK);
    CHECK_EQ(pcm.frames, 2u);
    CHECK_EQ(pcm.channels, 2u);
    CHECK_EQ(pcm.samples[0], 0);
    CHECK_EQ(pcm.samples[1], 127 * 256);
    CHECK_EQ(pcm.samples[2], -128 * 256);
    CHECK_EQ(pcm.samples[3], 0);
    motech_pcm_release(&pcm);

    /* a partial last frame is dropped */
    const uint8_t ragged[] = {1, 0, 2, 0, 3};
    n = make_wav(wav, 1, 1, 8000, 16, ragged, sizeof(ragged), false);
    CHECK_EQ(motech_audio_wav_load(wav, n, &pcm), MOTECH_OK);
    CHECK_EQ(pcm.frames, 2u);
    motech_pcm_release(&pcm);

    /* it plays through the mixer */
    n = make_wav(wav, 1, 1, 8000, 16, s16, sizeof(s16), false);
    CHECK_EQ(motech_audio_wav_load(wav, n, &pcm), MOTECH_OK);
    fresh(8000, "1", "1");
    CHECK(play(&pcm, MOTECH_AUDIO_SFX, 1.0f, 0.0f, false) > 0);
    int16_t out[4];
    mix(out, 2);
    CHECK_EQ(out[0], 1000);
    CHECK_EQ(out[2], -1000);
    motech_pcm_release(&pcm);

    /* refused input: format tag, bit depth, channels, order, empty data, bad sizes */
    n = make_wav(wav, 3, 1, 8000, 16, s16, sizeof(s16), false);
    CHECK_EQ(motech_audio_wav_load(wav, n, &pcm), MOTECH_ERR_FORMAT);
    n = make_wav(wav, 1, 1, 8000, 24, s16, sizeof(s16), false);
    CHECK_EQ(motech_audio_wav_load(wav, n, &pcm), MOTECH_ERR_FORMAT);
    n = make_wav(wav, 1, 6, 8000, 16, s16, sizeof(s16), false);
    CHECK_EQ(motech_audio_wav_load(wav, n, &pcm), MOTECH_ERR_FORMAT);
    n = make_wav(wav, 1, 1, 0, 16, s16, sizeof(s16), false);
    CHECK_EQ(motech_audio_wav_load(wav, n, &pcm), MOTECH_ERR_FORMAT);
    n = make_wav(wav, 1, 1, 8000, 16, s16, 0, false);
    CHECK_EQ(motech_audio_wav_load(wav, n, &pcm), MOTECH_ERR_FORMAT);
    n = make_wav(wav, 1, 1, 8000, 16, s16, sizeof(s16), false);
    put32(wav + 40, 9999); /* data length beyond the file */
    CHECK_EQ(motech_audio_wav_load(wav, n, &pcm), MOTECH_ERR_FORMAT);
    CHECK(pcm.samples == nullptr);
    n = make_wav(wav, 1, 1, 8000, 16, s16, sizeof(s16), false);
    put_tag(wav + 12, 'd', 'a', 't', 'a'); /* data where fmt belongs */
    CHECK_EQ(motech_audio_wav_load(wav, n, &pcm), MOTECH_ERR_FORMAT);
    n = make_wav(wav, 1, 1, 8000, 16, s16, sizeof(s16), false);
    put_tag(wav, 'R', 'I', 'F', 'X');
    CHECK_EQ(motech_audio_wav_load(wav, n, &pcm), MOTECH_ERR_FORMAT);
    CHECK_EQ(motech_audio_wav_load(nullptr, 4, &pcm), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_audio_wav_load(wav, n, nullptr), MOTECH_ERR_INVALID);

    /* every cut of a good file is refused without reading out of bounds */
    n = make_wav(wav, 1, 2, 44100, 16, s16, sizeof(s16), true);
    for (size_t cut = 0; cut < n; cut++) {
        uint8_t *copy = (uint8_t *)malloc(cut ? cut : 1);
        CHECK(copy != nullptr);
        if (!copy) {
            return;
        }
        memcpy(copy, wav, cut);
        int rc = motech_audio_wav_load(copy, cut, &pcm);
        CHECK_EQ(rc, MOTECH_ERR_FORMAT);
        free(copy);
    }
}

/* Rates outside the output range, sources and handles that no mixer may touch. */
static void test_hostile_mixer(void) {
    const uint32_t refused[] = {0, 37, 984, 7999, 192001, UINT32_MAX};
    MoTechAudioDryFade fade;
    for (size_t i = 0; i < sizeof(refused) / sizeof(refused[0]); i++) {
        CHECK(motech_soft_mixer_create(refused[i], nullptr) == nullptr);
        CHECK_EQ(motech_audio_dry_fade_init(&fade, refused[i]), MOTECH_ERR_INVALID);
    }
    MoTechSoftMixer *fastest = motech_soft_mixer_create(192000, nullptr);
    CHECK(fastest != nullptr);
    motech_soft_mixer_destroy(fastest);
    motech_soft_mixer_destroy(nullptr);
    CHECK_EQ(motech_soft_mixer_active_voices(nullptr), 0u);
    CHECK(!motech_audio_api_complete(nullptr));

    /* a lying frame count or source rate is refused before a sample is read */
    fresh(8000, "1", "1");
    int16_t tone[] = {1000};
    MoTechPcm huge = {tone, (size_t)1 << 30, 1, 8000};
    MoTechPcm endless = {tone, SIZE_MAX, 1, 8000};
    MoTechPcm racing = {tone, 1, 1, 768001};
    MoTechPcm absurd = {tone, 1, 1, UINT32_MAX};
    MoTechPcm fastest_source = {tone, 1, 1, 768000};
    MoTechPcm good = {tone, 1, 1, 8000};
    CHECK_EQ(play(&huge, MOTECH_AUDIO_SFX, 1.0f, 0.0f, false), MOTECH_ERR_INVALID);
    CHECK_EQ(play(&endless, MOTECH_AUDIO_SFX, 1.0f, 0.0f, false), MOTECH_ERR_INVALID);
    CHECK_EQ(play(&racing, MOTECH_AUDIO_SFX, 1.0f, 0.0f, false), MOTECH_ERR_INVALID);
    CHECK_EQ(play(&absurd, MOTECH_AUDIO_SFX, 1.0f, 0.0f, false), MOTECH_ERR_INVALID);
    CHECK_EQ(play(&good, MOTECH_AUDIO_SFX, INFINITY, 0.0f, false), MOTECH_ERR_INVALID);
    CHECK_EQ(play(&good, MOTECH_AUDIO_SFX, -INFINITY, 0.0f, false), MOTECH_ERR_INVALID);
    CHECK_EQ(play(&good, MOTECH_AUDIO_SFX, 1.0f, NAN, false), MOTECH_ERR_INVALID);
    CHECK_EQ(play(&good, MOTECH_AUDIO_SFX, 1.0f, INFINITY, false), MOTECH_ERR_INVALID);
    CHECK_EQ(play(&good, MOTECH_AUDIO_SFX, 1.0f, -INFINITY, false), MOTECH_ERR_INVALID);
    CHECK(play(&fastest_source, MOTECH_AUDIO_SFX, 1.0f, 0.0f, false) > 0);
    int id = play(&good, MOTECH_AUDIO_SFX, 1.0f, 0.0f, true);
    CHECK_EQ(g_api->set_gain(g_api->self, id, INFINITY), MOTECH_ERR_INVALID);
    CHECK_EQ(g_api->set_gain(g_api->self, id, -INFINITY), MOTECH_ERR_INVALID);

    MoTechPlayDesc d = {&good, MOTECH_AUDIO_SFX, 1.0f, 0.0f, false};
    int16_t out[2] = {7, 7};
    CHECK_EQ(g_api->play_pcm(nullptr, &d), MOTECH_ERR_INVALID);
    CHECK_EQ(g_api->stop_voice(nullptr, id), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(g_api->set_gain(nullptr, id, 1.0f), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(g_api->mix_frames(nullptr, out, 1), MOTECH_ERR_INVALID);
    CHECK_EQ(g_api->mix_frames(g_api->self, out, (size_t)INT_MAX + 1), MOTECH_ERR_INVALID);
    CHECK_EQ(g_api->mix_frames(g_api->self, out, SIZE_MAX), MOTECH_ERR_INVALID);
    CHECK_EQ(out[0], 7);

    /* volume cvars that are no number or far out of range stay within 0 to 1 */
    const char *const volumes[] = {"nan", "-inf", "-1e30", "inf", "1e30"};
    const int16_t heard[] = {0, 0, 0, 1000, 1000};
    for (size_t i = 0; i < sizeof(heard) / sizeof(heard[0]); i++) {
        fresh(8000, volumes[i], "1");
        CHECK(play(&good, MOTECH_AUDIO_SFX, 1.0f, 0.0f, false) > 0);
        mix(out, 1);
        CHECK_EQ(out[0], heard[i]);
        CHECK_EQ(out[1], heard[i]);
    }
}

/* A source far slower than the mixer lasts as long as its own rate says, then frees its voice. */
static void test_slow_source(uint32_t hz) {
    static int16_t out[2 * 700];
    int16_t tone[] = {1000, 2000, 3000};
    MoTechPcm pcm = {tone, 3, 1, hz};
    fresh(8000, "1", "1");
    CHECK(play(&pcm, MOTECH_AUDIO_SFX, 1.0f, 0.0f, false) > 0);
    mix(out, 700);
    uint64_t step = ((uint64_t)hz << 32) / 8000u;
    uint64_t end = (uint64_t)3 << 32;
    size_t frames = (size_t)((end + step - 1) / step);
    CHECK(frames < 700);
    for (size_t f = 0; f < 700; f++) {
        int16_t expected = f < frames ? tone[(f * step) >> 32] : 0;
        CHECK_EQ(out[f * 2], expected);
    }
    CHECK_EQ(motech_soft_mixer_active_voices(g_mixer), 0u);
}

/* WAV headers that lie about a size or name an odd rate. */
static void test_hostile_wav(void) {
    uint8_t wav[64];
    int16_t junk = 0;
    MoTechPcm pcm = {&junk, 1, 1, 1};
    const uint8_t s16[] = {0xe8, 0x03};
    const uint32_t rates[] = {37, 984, UINT32_MAX};
    for (size_t i = 0; i < sizeof(rates) / sizeof(rates[0]); i++) {
        size_t n = make_wav(wav, 1, 1, rates[i], 16, s16, sizeof(s16), false);
        CHECK_EQ(motech_audio_wav_load(wav, n, &pcm), MOTECH_OK);
        CHECK_EQ(pcm.sample_rate, rates[i]);
        motech_pcm_release(&pcm);
    }
    size_t n = make_wav(wav, 1, 1, 8000, 16, s16, sizeof(s16), false);
    put32(wav + 40, UINT32_MAX); /* the data chunk */
    pcm.samples = &junk;
    CHECK_EQ(motech_audio_wav_load(wav, n, &pcm), MOTECH_ERR_FORMAT);
    CHECK(pcm.samples == nullptr);
    n = make_wav(wav, 1, 1, 8000, 16, s16, sizeof(s16), false);
    put32(wav + 16, UINT32_MAX); /* the fmt chunk */
    CHECK_EQ(motech_audio_wav_load(wav, n, &pcm), MOTECH_ERR_FORMAT);
    put32(wav + 16, 15);
    CHECK_EQ(motech_audio_wav_load(wav, n, &pcm), MOTECH_ERR_FORMAT);
    CHECK_EQ(motech_audio_wav_load(wav, 0, &pcm), MOTECH_ERR_FORMAT);

    /* a data chunk of odd size may end the file without its pad byte, and half a frame is cut */
    n = make_wav(wav, 1, 1, 8000, 16, s16, sizeof(s16), false);
    wav[n] = 0x55;
    put32(wav + 40, sizeof(s16) + 1u);
    CHECK_EQ(motech_audio_wav_load(wav, n + 1u, &pcm), MOTECH_OK);
    CHECK_EQ(pcm.frames, 1u);
    CHECK_EQ(pcm.samples[0], 1000);
    motech_pcm_release(&pcm);
    put32(wav + 40, 1); /* less than one frame */
    CHECK_EQ(motech_audio_wav_load(wav, n, &pcm), MOTECH_ERR_FORMAT);
}

/* Counts beyond any buffer, and finite samples whose sum leaves the float range. */
static void test_hostile_stream(void) {
    float loud[] = {FLT_MAX, -FLT_MAX};
    float out[] = {7.0f, 7.0f};
    const float *buses[MOTECH_AUDIO_MAX_BUSES];
    for (size_t b = 0; b < MOTECH_AUDIO_MAX_BUSES; b++) {
        buses[b] = loud;
    }
    MoTechAudioStats stats = {0};
    const size_t counts[] = {(size_t)INT_MAX + 1, SIZE_MAX};
    MoTechAudioDryFade fade;
    CHECK_EQ(motech_audio_dry_fade_init(&fade, 48000), MOTECH_OK);
    for (size_t i = 0; i < sizeof(counts) / sizeof(counts[0]); i++) {
        CHECK_EQ(motech_audio_limit(buses, 1, out, counts[i], &stats), MOTECH_ERR_INVALID);
        CHECK_EQ(motech_audio_stats_pull(&stats, out, counts[i], 1, false), MOTECH_ERR_INVALID);
        CHECK_EQ(motech_audio_dry_fade_apply(&fade, out, counts[i], 0), MOTECH_ERR_INVALID);
    }
    CHECK_EQ(out[0], 7.0f);
    CHECK_EQ(stats.pulls, 0u);

    CHECK_EQ(motech_audio_limit(buses, MOTECH_AUDIO_MAX_BUSES, out, 1, &stats), 1);
    CHECK_EQ(out[0], 1.0f);
    CHECK_EQ(out[1], -1.0f);
    CHECK_EQ(stats.limiter_touches, 2u);
    CHECK_EQ(stats.bus_clipped[MOTECH_AUDIO_MAX_BUSES - 1].left, 1u);

    CHECK_EQ(motech_audio_stats_pull(&stats, nullptr, 0, SIZE_MAX, false), 0);
    CHECK_EQ(stats.lowest_ring_fill, SIZE_MAX);
}

static void test_conformance(void) {
    fresh(44100, "0.8", "0.25");
    MoTechConformance report;
    motech_conformance_init(&report, nullptr, nullptr);
    CHECK_EQ(motech_conformance_audio(&report, g_api, g_cvars), MOTECH_OK);
    CHECK_EQ(report.failed, 0u);
    CHECK(report.passed > 25u);
    /* the check leaves the volumes as it found them */
    CHECK_STR(test_cvar(g_cvars, "s_volume")->string, "0.8");
    CHECK_STR(test_cvar(g_cvars, "s_musicvolume")->string, "0.25");

    fresh(44100, "0.8", "0.25");
    motech_conformance_init(&report, nullptr, nullptr);
    CHECK_EQ(motech_conformance_audio(&report, g_api, nullptr), MOTECH_OK);

    MoTechAudioApi broken = *g_api;
    broken.set_gain = nullptr;
    motech_conformance_init(&report, nullptr, nullptr);
    CHECK_EQ(motech_conformance_audio(&report, &broken, g_cvars), MOTECH_ERR_CONTRACT);
    CHECK(report.first_failure[0] != 0);
    motech_conformance_init(&report, nullptr, nullptr);
    CHECK_EQ(motech_conformance_audio(&report, nullptr, nullptr), MOTECH_ERR_CONTRACT);

    /* a backend that ignores the volume cvars fails the check */
    fresh(44100, "0.8", "0.25");
    MoTechCvarRegistry *other = motech_cvar_registry_create();
    motech_cvar_register(other, "s_volume", "0.8", MOTECH_CVAR_ARCHIVE);
    motech_cvar_register(other, "s_musicvolume", "0.25", MOTECH_CVAR_ARCHIVE);
    motech_conformance_init(&report, nullptr, nullptr);
    CHECK_EQ(motech_conformance_audio(&report, g_api, other), MOTECH_ERR_CONTRACT);
    motech_cvar_registry_destroy(other);
}

/* Final limiter, exit stats and dry fade. */

static float peak_of(const float *samples, size_t count) {
    float peak = 0.0f;
    for (size_t i = 0; i < count; i++) {
        peak = fmaxf(peak, fabsf(samples[i]));
    }
    return peak;
}

static void test_limiter_loud_mix(void) {
    static float loud[2 * 512], out[2 * 512];
    for (size_t i = 0; i < (size_t)2 * 512; i++) {
        loud[i] = i % 2 == 0 ? 1.0f : -1.0f;
    }
    const float *buses[] = {loud, loud, loud, loud};
    MoTechAudioStats stats = {0};
    CHECK_EQ(motech_audio_limit(buses, 4, out, 512, &stats), 512);
    CHECK_EQ(stats.limiter_touches, 1024u);
    CHECK_EQ(peak_of(out, (size_t)2 * 512), 1.0f);
    CHECK_EQ(out[0], 1.0f);
    CHECK_EQ(out[1], -1.0f);
    CHECK_EQ(stats.mix_clipped.left + stats.mix_clipped.right, 0u);
    for (size_t b = 0; b < MOTECH_AUDIO_MAX_BUSES; b++) {
        CHECK_EQ(stats.bus_clipped[b].left + stats.bus_clipped[b].right, 0u);
    }

    /* two full buses reach full scale exactly, which is no touch, and counts add up */
    CHECK_EQ(motech_audio_limit(buses, 2, out, 512, &stats), 512);
    CHECK_EQ(stats.limiter_touches, 1024u);
    CHECK_EQ(peak_of(out, (size_t)2 * 512), 1.0f);
}

static void test_limiter_counts(void) {
    float first[] = {0.5f, 1.5f, 1.0f, -0.25f};
    float second[] = {0.25f, 1.0f, 1.0f, -2.0f};
    float third[] = {0.0f, 0.0f, 0.5f, 0.0f};
    const float *buses[] = {first, second, third};
    float out[4];
    MoTechAudioStats stats = {0};
    CHECK_EQ(motech_audio_limit(buses, 3, out, 2, &stats), 2);
    CHECK_EQ(out[0], 0.375f);
    CHECK_EQ(out[1], 1.0f);  /* 1.25 is clamped */
    CHECK_EQ(out[2], 1.0f);  /* 1.25 is clamped */
    CHECK_EQ(out[3], -1.0f); /* -1.125 is clamped */
    CHECK_EQ(stats.limiter_touches, 3u);
    CHECK_EQ(stats.bus_clipped[0].left, 0u);
    CHECK_EQ(stats.bus_clipped[0].right, 1u);
    CHECK_EQ(stats.bus_clipped[1].left, 0u);
    CHECK_EQ(stats.bus_clipped[1].right, 1u);
    CHECK_EQ(stats.mix_clipped.left, 0u);
    CHECK_EQ(stats.mix_clipped.right, 0u);

    /* the output may be one of the buses */
    CHECK_EQ(motech_audio_limit(buses, 3, first, 2, &stats), 2);
    for (size_t i = 0; i < 4; i++) {
        CHECK_EQ(first[i], out[i]);
    }
}

static void test_limiter_refusals(void) {
    float good[] = {0.5f, 0.5f};
    float bad[] = {0.5f, NAN};
    float out[] = {7.0f, 7.0f};
    const float *one[] = {good};
    const float *hole[] = {good, nullptr};
    const float *broken[] = {good, bad};
    const float *many[MOTECH_AUDIO_MAX_BUSES + 1];
    for (size_t i = 0; i <= MOTECH_AUDIO_MAX_BUSES; i++) {
        many[i] = good;
    }
    MoTechAudioStats stats = {0};
    CHECK_EQ(motech_audio_limit(nullptr, 1, out, 1, &stats), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_audio_limit(one, 0, out, 1, &stats), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_audio_limit(many, MOTECH_AUDIO_MAX_BUSES + 1, out, 1, &stats),
             MOTECH_ERR_INVALID);
    CHECK_EQ(motech_audio_limit(hole, 2, out, 1, &stats), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_audio_limit(broken, 2, out, 1, &stats), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_audio_limit(one, 1, nullptr, 1, &stats), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_audio_limit(one, 1, out, 1, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(out[0], 7.0f);
    CHECK_EQ(stats.limiter_touches, 0u);
    CHECK_EQ(stats.bus_clipped[0].left, 0u);
    CHECK_EQ(motech_audio_limit(one, 1, nullptr, 0, &stats), 0);
}

static void test_stats_pull(void) {
    const float sound[] = {0.5f, 0.0f, 0.0f, -0.5f};
    const float tail[] = {0.5f, 0.5f, 0.0f, 0.0f, 0.0f, 0.0f};
    const float quiet[] = {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
    MoTechAudioStats stats = {0};
    CHECK_EQ(motech_audio_stats_pull(&stats, sound, 2, 900, false), 2);
    CHECK_EQ(stats.silent_frames, 0u); /* one silent side is no silent frame */
    CHECK_EQ(stats.lowest_ring_fill, 900u);
    CHECK_EQ(motech_audio_stats_pull(&stats, tail, 3, 300, false), 3);
    CHECK_EQ(motech_audio_stats_pull(&stats, quiet, 4, 0, true), 4);
    CHECK_EQ(motech_audio_stats_pull(&stats, sound, 2, 500, false), 2);
    CHECK_EQ(motech_audio_stats_pull(&stats, quiet, 3, 700, true), 3);
    CHECK_EQ(stats.pulls, 5u);
    CHECK_EQ(stats.underruns, 2u);
    CHECK_EQ(stats.silent_frames, 9u);
    CHECK_EQ(stats.longest_silent_hole, 6u); /* a hole spans pulls */
    CHECK_EQ(stats.silent_hole, 3u);
    CHECK_EQ(stats.lowest_ring_fill, 0u);

    CHECK_EQ(motech_audio_stats_pull(nullptr, sound, 2, 1, false), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_audio_stats_pull(&stats, nullptr, 2, 1, true), MOTECH_ERR_INVALID);
    CHECK_EQ(stats.pulls, 5u);
    CHECK_EQ(stats.underruns, 2u);
}

/* What one faded stream showed: its last frame, its largest step and its peak. */
typedef struct FadeTrace {
    MoTechAudioDryFade fade;
    float last[2];
    float step;
    float peak;
} FadeTrace;

static void trace_block(FadeTrace *t, size_t frames, size_t real_frames) {
    static float block[2 * 1024];
    for (size_t f = 0; f < frames; f++) {
        block[f * 2] = f < real_frames ? 1.0f : NAN; /* a dry sample is never read */
        block[f * 2 + 1] = f < real_frames ? -0.5f : NAN;
    }
    CHECK_EQ(motech_audio_dry_fade_apply(&t->fade, block, frames, real_frames), (int)frames);
    for (size_t i = 0; i < frames * 2; i++) {
        t->step = fmaxf(t->step, fabsf(block[i] - t->last[i % 2]));
        t->peak = fmaxf(t->peak, fabsf(block[i]));
        t->last[i % 2] = block[i];
    }
}

static void check_dry_fade(uint32_t rate, uint32_t length, size_t size) {
    FadeTrace t = {0};
    CHECK_EQ(motech_audio_dry_fade_init(&t.fade, rate), MOTECH_OK);
    CHECK_EQ(t.fade.length, length);
    size_t blocks = length / size + 1;
    for (size_t i = 0; i < blocks; i++) {
        trace_block(&t, size, size);
    }
    CHECK_EQ(t.last[0], 1.0f);
    CHECK_EQ(t.last[1], -0.5f);
    trace_block(&t, size, size - 7); /* a short gap, then audio returns mid fade */
    trace_block(&t, size, 3);
    trace_block(&t, size, size / 2);
    for (size_t i = 0; i < blocks; i++) {
        trace_block(&t, size, 0);
    }
    CHECK_EQ(t.last[0], 0.0f);
    CHECK_EQ(t.last[1], 0.0f);
    for (size_t i = 0; i < blocks; i++) {
        trace_block(&t, size, size);
    }
    CHECK_EQ(t.last[0], 1.0f);
    CHECK(t.peak <= 1.0f);
    CHECK(t.step <= 2.0f / (float)length + 0.00001f); /* no click anywhere */
}

static void test_dry_fade(void) {
    const uint32_t rates[] = {8000, 11025, 48000, 192000};
    const uint32_t lengths[] = {40, 55, 240, 960};
    const size_t sizes[] = {37, 256, 512, 984, 1024};
    for (size_t r = 0; r < 4; r++) {
        for (size_t s = 0; s < sizeof(sizes) / sizeof(sizes[0]); s++) {
            check_dry_fade(rates[r], lengths[r], sizes[s]);
        }
    }

    /* the fade is linear: the first and the middle frame of a fade in and of a fade out */
    MoTechAudioDryFade fade;
    CHECK_EQ(motech_audio_dry_fade_init(&fade, 8000), MOTECH_OK);
    float block[2 * 40];
    for (size_t i = 0; i < (size_t)2 * 40; i++) {
        block[i] = 1.0f;
    }
    CHECK_EQ(motech_audio_dry_fade_apply(&fade, block, 40, 40), 40);
    CHECK_EQ(block[0], 1.0f / 40.0f);
    CHECK_EQ(block[38], 0.5f); /* the left side of frame 19 */
    CHECK_EQ(block[78], 1.0f); /* the left side of frame 39 */
    CHECK_EQ(motech_audio_dry_fade_apply(&fade, block, 40, 0), 40);
    CHECK_EQ(block[0], 39.0f / 40.0f);
    CHECK_EQ(block[38], 0.5f);
    CHECK_EQ(block[78], 0.0f);
}

static void test_dry_fade_refusals(void) {
    MoTechAudioDryFade fade = {0};
    float block[] = {0.5f, INFINITY};
    CHECK_EQ(motech_audio_dry_fade_apply(&fade, block, 1, 0), MOTECH_ERR_INVALID); /* unstarted */
    CHECK_EQ(motech_audio_dry_fade_init(nullptr, 48000), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_audio_dry_fade_init(&fade, 0), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_audio_dry_fade_init(&fade, 500000), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_audio_dry_fade_init(&fade, 48000), MOTECH_OK);
    CHECK_EQ(motech_audio_dry_fade_apply(nullptr, block, 1, 0), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_audio_dry_fade_apply(&fade, nullptr, 1, 0), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_audio_dry_fade_apply(&fade, block, 1, 2), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_audio_dry_fade_apply(&fade, block, 1, 1), MOTECH_ERR_INVALID);
    CHECK_EQ(block[0], 0.5f);
    CHECK_EQ(motech_audio_dry_fade_apply(&fade, nullptr, 0, 0), 0);
}

/* The sum of finite buses keeps its sign even where a float running sum would leave the range. */
static void test_limiter_huge_sum(void) {
    float up[] = {FLT_MAX, -FLT_MAX};
    float down[] = {-FLT_MAX, FLT_MAX};
    const float *buses[] = {up, up, up, down, down, down, down, down};
    float out[2];
    MoTechAudioStats stats = {0};
    CHECK_EQ(motech_audio_limit(buses, 8, out, 1, &stats), 1);
    CHECK_EQ(out[0], -1.0f);
    CHECK_EQ(out[1], 1.0f);
    CHECK_EQ(stats.limiter_touches, 2u);

    /* subnormal and huge samples that cancel give a finite in range mix */
    float tiny[] = {FLT_TRUE_MIN, -FLT_TRUE_MIN};
    const float *small[] = {up, down, tiny};
    CHECK_EQ(motech_audio_limit(small, 3, out, 1, &stats), 1);
    CHECK(isfinite(out[0]) && fabsf(out[0]) <= 1.0f);
    CHECK(isfinite(out[1]) && fabsf(out[1]) <= 1.0f);
}

/* Finite samples of any size never turn into Inf or NaN inside a fade. */
static void test_dry_fade_huge(float amplitude) {
    MoTechAudioDryFade fade;
    CHECK_EQ(motech_audio_dry_fade_init(&fade, 192000), MOTECH_OK);
    static float block[2 * 1000];
    /* fade in, a gap inside the fade out, a return, then a whole fade out */
    const size_t real[] = {1000, 400, 1000, 0, 0};
    for (size_t i = 0; i < sizeof(real) / sizeof(real[0]); i++) {
        for (size_t s = 0; s < (size_t)2 * 1000; s++) {
            block[s] = s % 2 == 0 ? amplitude : -amplitude;
        }
        CHECK_EQ(motech_audio_dry_fade_apply(&fade, block, 1000, real[i]), 1000);
        bool bounded = true;
        for (size_t s = 0; s < (size_t)2 * 1000; s++) {
            bounded = bounded && isfinite(block[s]) && fabsf(block[s]) <= amplitude;
        }
        CHECK(bounded);
    }
    CHECK_EQ(block[(size_t)2 * 999], 0.0f);
    CHECK_EQ(block[(size_t)2 * 999 + 1], 0.0f);
}

/* A 1 Hz source lasts a second of output, however the host slices its pulls. */
static void test_odd_pulls(size_t pull) {
    static int16_t out[2 * 8100];
    int16_t tone[] = {1000};
    MoTechPcm pcm = {tone, 1, 1, 1};
    fresh(8000, "1", "1");
    int id = play(&pcm, MOTECH_AUDIO_SFX, 1.0f, 0.0f, false);
    CHECK(id > 0);
    for (size_t done = 0; done < 8100;) {
        size_t n = 8100 - done < pull ? 8100 - done : pull;
        mix(out + done * 2, n);
        done += n;
    }
    /* the step is cut to 32.32, so the last frame is heard once more */
    CHECK_EQ(out[(size_t)2 * 8000], 1000);
    CHECK_EQ(out[(size_t)2 * 8001], 0);
    /* the finished one shot leaves a stale handle */
    CHECK_EQ(g_api->stop_voice(g_api->self, id), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(g_api->set_gain(g_api->self, id, 1.0f), MOTECH_ERR_NOT_FOUND);
}

int main(void) {
    test_begin();
    test_limiter_huge_sum();
    test_dry_fade_huge(1e30f);
    test_dry_fade_huge(FLT_MAX);
    test_odd_pulls(1);
    test_odd_pulls(37);
    test_odd_pulls(984);
    test_cvars();
    test_mixing_math();
    test_resampling_and_loop();
    test_voices();
    test_determinism();
    test_wav();
    test_hostile_mixer();
    test_slow_source(37);
    test_slow_source(984);
    test_hostile_wav();
    test_hostile_stream();
    test_conformance();
    test_limiter_loud_mix();
    test_limiter_counts();
    test_limiter_refusals();
    test_stats_pull();
    test_dry_fade();
    test_dry_fade_refusals();
    motech_soft_mixer_destroy(g_mixer);
    motech_cvar_registry_destroy(g_cvars);
    return test_finish();
}
