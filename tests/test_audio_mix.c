/* The end of a mix: the crossfeed in float, the limiter over every bus and 16 bit once. */
#include <float.h>
#include <limits.h>

#include "check.h"
#include "motech/audio.h"
#include "motech/audio_spatial.h"

/* At 48000 Hz a lowered gain stays 960 frames and comes back with a time constant of 4800. */
enum : uint32_t { RATE = 48000, HOLD = 960, RECOVER = 4800 };
constexpr double TURN = 6.283185307179586;
constexpr size_t PERIOD = 800; /* frames of a 60 Hz wave */
constexpr size_t WAVE = PERIOD * 3;

/* The bus gain of these tests where buses share a mix: 6 dB of headroom. */
constexpr float HALF = 0.5f;

static int start(MoTechAudioLimiter *limiter, uint32_t channels, uint32_t rate, float ceiling,
                 float bus_gain) {
    const MoTechAudioLimiterDesc desc = {
        .channels = channels, .sample_rate = rate, .ceiling = ceiling, .bus_gain = bus_gain};
    return motech_audio_limiter_init(limiter, &desc);
}

static MoTechAudioLimiter started(uint32_t channels) {
    MoTechAudioLimiter limiter = {0};
    CHECK_EQ(start(&limiter, channels, RATE, MOTECH_AUDIO_CEILING, HALF), MOTECH_OK);
    return limiter;
}

/* Limits frames of one bus through a limiter and returns the counters. */
static void limit_one(MoTechAudioLimiter *limiter, const float *bus, float *out, size_t frames,
                      MoTechAudioStats *stats) {
    const float *buses[] = {bus};
    const MoTechAudioMix mix = {buses, 1, out, frames};
    CHECK_EQ(motech_audio_limit(limiter, &mix, stats), (int)frames);
}

static void test_quiet_passes(void) {
    const float first[] = {0.5f, 1.0f, -0.5f, -0.25f};
    const float second[] = {0.25f, 0.5f, -1.0f, 0.125f};
    const float *buses[] = {first, second};
    float out[4];
    MoTechAudioLimiter limiter = started(2);
    MoTechAudioStats stats = {0};
    CHECK_EQ(motech_audio_limit(&limiter, &(MoTechAudioMix){buses, 2, out, 2}, &stats), 2);
    const float expected[] = {0.375f, 0.75f, -0.75f, -0.0625f};
    for (size_t i = 0; i < 4; i++) {
        CHECK_EQ(out[i], expected[i]);
    }
    CHECK_EQ(stats.limiter_touches, 0u);
    CHECK_EQ(stats.sum_peak, 0.75f);
}

/* A peak lowers both sides at once, the gain holds, then it comes back and quiet sound is exact. */
static void test_hold_and_recover(void) {
    static float quiet[2 * 1000], out[2 * 1000];
    for (size_t i = 0; i < (size_t)2 * 1000; i++) {
        quiet[i] = 0.2f;
    }
    const float loud[] = {4.0f, -1.0f};
    MoTechAudioLimiter limiter = started(2);
    MoTechAudioStats stats = {0};
    limit_one(&limiter, loud, out, 1, &stats);
    const float low = MOTECH_AUDIO_CEILING / 2.0f;
    CHECK_NEAR(out[0], MOTECH_AUDIO_CEILING, 1e-6);
    CHECK_NEAR(out[1], -0.5f * low, 1e-6);
    CHECK_EQ(stats.limiter_touches, 1u);
    CHECK_EQ(stats.sum_peak, 2.0f);
    CHECK_EQ(stats.bus_clipped[0].channel[0], 1u);
    CHECK_EQ(stats.bus_clipped[0].channel[1], 0u);

    limit_one(&limiter, quiet, out, HOLD, &stats);
    CHECK_EQ(out[0], 0.1f * low);
    CHECK_EQ(out[(size_t)2 * (HOLD - 1)], 0.1f * low);
    for (size_t done = 0; done < RECOVER; done += 800) {
        limit_one(&limiter, quiet, out, 800, &stats);
    }
    double gain = 1.0 - (1.0 - (double)low) * exp(-1.0);
    CHECK_NEAR(out[(size_t)2 * 799], 0.1 * gain, 1e-4);
    for (size_t done = 0; done < (size_t)RECOVER * 7; done += 800) {
        limit_one(&limiter, quiet, out, 800, &stats);
    }
    CHECK_EQ(out[0], 0.1f);
    CHECK_EQ(limiter.gain, 1.0f);
    CHECK_EQ(stats.limiter_touches, 1u);
    CHECK_EQ(stats.mix_clipped.channel[0] + stats.mix_clipped.channel[1], 0u);
}

/* Fills both sides of three periods of a 60 Hz sine. */
static void fill_wave(float *wave, double amplitude) {
    for (size_t i = 0; i < WAVE; i++) {
        float sample = (float)(amplitude * sin(TURN * (double)i / (double)PERIOD));
        wave[i * 2] = sample;
        wave[i * 2 + 1] = sample;
    }
}

/* From its second period on a loud steady wave is the same wave at one gain, not one cut flat. */
static void check_shape(const float *sum, const float *out, float gain) {
    size_t wrong = 0;
    for (size_t i = PERIOD * 2; i < WAVE * 2; i++) {
        wrong += fabsf(out[i] - sum[i] * gain) > 1e-6f ? 1u : 0u;
    }
    CHECK_EQ(wrong, 0u);
}

static void test_wave_keeps_its_shape(void) {
    static float wave[2 * WAVE], sum[2 * WAVE], whole[2 * WAVE], cut[2 * WAVE];
    fill_wave(wave, 3.0);
    for (size_t i = 0; i < 2 * WAVE; i++) {
        sum[i] = wave[i] * HALF;
    }
    MoTechAudioLimiter limiter = started(2);
    MoTechAudioStats stats = {0};
    limit_one(&limiter, wave, whole, WAVE, &stats);
    check_shape(sum, whole, MOTECH_AUDIO_CEILING / 1.5f);

    MoTechAudioLimiter other = started(2);
    MoTechAudioStats counted = {0};
    size_t step = 1;
    for (size_t done = 0; done < WAVE; done += step, step = step % 97 + 5) {
        step = step < WAVE - done ? step : WAVE - done;
        limit_one(&other, wave + done * 2, cut + done * 2, step, &counted);
    }
    size_t differ = 0;
    for (size_t i = 0; i < 2 * WAVE; i++) {
        differ += whole[i] != cut[i] ? 1u : 0u;
    }
    CHECK_EQ(differ, 0u);
    CHECK_EQ(counted.limiter_touches, stats.limiter_touches);
}

/* Six channels turn down together and count on their own. */
static void test_surround(void) {
    const float bus[] = {0.5f, -0.5f, 0.0f, 0.0f, 0.0f, 8.0f};
    float out[6];
    MoTechAudioLimiter limiter = started(6);
    MoTechAudioStats stats = {0};
    limit_one(&limiter, bus, out, 1, &stats);
    CHECK_NEAR(out[5], MOTECH_AUDIO_CEILING, 1e-6);
    CHECK_NEAR(out[0], 0.25f * MOTECH_AUDIO_CEILING / 4.0f, 1e-6);
    CHECK_EQ(out[1], -out[0]);
    CHECK_EQ(stats.bus_clipped[0].channel[5], 1u);
    CHECK_EQ(stats.bus_clipped[0].channel[0], 0u);
}

/* The sum of finite buses keeps its sign even where a float running sum would leave the range. */
static void test_huge_sum(void) {
    const float up[] = {FLT_MAX, -FLT_MAX};
    const float down[] = {-FLT_MAX, FLT_MAX};
    const float *buses[] = {up, up, up, down, down, down, down, down};
    float out[2];
    MoTechAudioLimiter limiter = started(2);
    MoTechAudioStats stats = {0};
    CHECK_EQ(motech_audio_limit(&limiter, &(MoTechAudioMix){buses, 8, out, 1}, &stats), 1);
    CHECK(out[0] < 0.0f && out[0] >= -MOTECH_AUDIO_CEILING);
    CHECK(out[1] > 0.0f && out[1] <= MOTECH_AUDIO_CEILING);
    CHECK_EQ(stats.limiter_touches, 2u);

    /* subnormal and huge samples that cancel give a finite in range mix */
    const float tiny[] = {FLT_TRUE_MIN, -FLT_TRUE_MIN};
    const float *small[] = {up, down, tiny};
    CHECK_EQ(motech_audio_limit(&limiter, &(MoTechAudioMix){small, 3, out, 1}, &stats), 1);
    CHECK(fabsf(out[0]) <= 1.0f && fabsf(out[1]) <= 1.0f);
}

static void test_limiter_init(void) {
    MoTechAudioLimiter limiter = started(2);
    CHECK_EQ(limiter.hold, HOLD);
    CHECK_EQ(start(&limiter, 8, 8000, 1.0f, 1.0f), MOTECH_OK);
    CHECK_EQ(limiter.hold, 160u);
    CHECK_EQ(start(nullptr, 2, RATE, 1.0f, 1.0f), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_audio_limiter_init(&limiter, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(start(&limiter, 0, RATE, 1.0f, 1.0f), MOTECH_ERR_INVALID);
    CHECK_EQ(start(&limiter, 9, RATE, 1.0f, 1.0f), MOTECH_ERR_INVALID);
    CHECK_EQ(start(&limiter, 2, 7999, 1.0f, 1.0f), MOTECH_ERR_INVALID);
    CHECK_EQ(start(&limiter, 2, 192001, 1.0f, 1.0f), MOTECH_ERR_INVALID);
    const float refused[] = {0.0f, -0.5f, 1.5f, NAN, INFINITY};
    for (size_t i = 0; i < sizeof(refused) / sizeof(refused[0]); i++) {
        CHECK_EQ(start(&limiter, 2, RATE, refused[i], 1.0f), MOTECH_ERR_INVALID);
        CHECK_EQ(start(&limiter, 2, RATE, 1.0f, refused[i]), MOTECH_ERR_INVALID);
    }
    CHECK_EQ(limiter.channels, 8u);
}

/* One bus at a bus gain of 1 passes bit for bit up to and including the default ceiling. */
static void test_single_bus_headroom(void) {
    const float bus[] = {MOTECH_AUDIO_CEILING, -MOTECH_AUDIO_CEILING, 0.75f, -0.0f, FLT_TRUE_MIN,
                         1.0f / 3.0f};
    float out[6];
    MoTechAudioLimiter limiter = {0};
    MoTechAudioStats stats = {0};
    CHECK_EQ(start(&limiter, 2, RATE, MOTECH_AUDIO_CEILING, 1.0f), MOTECH_OK);
    limit_one(&limiter, bus, out, 3, &stats);
    CHECK_EQ(memcmp((const unsigned char *)out, (const unsigned char *)bus, sizeof(bus)), 0);
    CHECK_EQ(stats.limiter_touches, 0u);
    CHECK_EQ(stats.sum_peak, MOTECH_AUDIO_CEILING);
}

/* The ceiling is that of the limiter: the same bus passes under one and is held by a lower one. */
static void test_ceiling_is_configured(void) {
    const float bus[] = {0.9f, -0.45f};
    const float ceilings[] = {1.0f, MOTECH_AUDIO_CEILING, 0.5f};
    const float left[] = {0.9f, MOTECH_AUDIO_CEILING, 0.5f};
    const uint64_t touches[] = {0, 1, 1};
    for (size_t i = 0; i < 3; i++) {
        float out[2];
        MoTechAudioLimiter limiter = {0};
        MoTechAudioStats stats = {0};
        CHECK_EQ(start(&limiter, 2, RATE, ceilings[i], 1.0f), MOTECH_OK);
        limit_one(&limiter, bus, out, 1, &stats);
        CHECK_NEAR(out[0], left[i], 1e-6);
        CHECK_NEAR(out[1], -0.5f * left[i], 1e-6);
        CHECK_EQ(stats.limiter_touches, touches[i]);
    }
}

static void test_limiter_refusals(void) {
    float good[] = {4.0f, 4.0f};
    const float bad[] = {0.5f, NAN};
    float out[] = {7.0f, 7.0f};
    const float *many[MOTECH_AUDIO_MAX_BUSES + 1];
    for (size_t i = 0; i <= MOTECH_AUDIO_MAX_BUSES; i++) {
        many[i] = good;
    }
    const float *hole[] = {good, nullptr};
    const float *broken[] = {good, bad};
    MoTechAudioLimiter limiter = started(2);
    MoTechAudioLimiter unstarted = {0};
    MoTechAudioStats stats = {0};
    const MoTechAudioMix refused[] = {{nullptr, 1, out, 1},
                                      {many, 0, out, 1},
                                      {many, MOTECH_AUDIO_MAX_BUSES + 1, out, 1},
                                      {hole, 2, out, 1},
                                      {broken, 2, out, 1},
                                      {many, 1, nullptr, 1},
                                      {many, 1, out, (size_t)INT_MAX + 1},
                                      {many, 1, out, SIZE_MAX}};
    for (size_t i = 0; i < sizeof(refused) / sizeof(refused[0]); i++) {
        CHECK_EQ(motech_audio_limit(&limiter, &refused[i], &stats), MOTECH_ERR_INVALID);
    }
    const MoTechAudioMix whole = {many, 1, out, 1};
    CHECK_EQ(motech_audio_limit(nullptr, &whole, &stats), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_audio_limit(&unstarted, &whole, &stats), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_audio_limit(&limiter, nullptr, &stats), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_audio_limit(&limiter, &whole, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(out[0], 7.0f);
    CHECK_EQ(limiter.gain, 1.0f);
    CHECK_EQ(stats.limiter_touches, 0u);
    CHECK_EQ(stats.bus_clipped[0].channel[0], 0u);
    CHECK_EQ(motech_audio_limit(&limiter, &(MoTechAudioMix){many, 1, nullptr, 0}, &stats), 0);

    /* the output may be one of the buses */
    CHECK_EQ(motech_audio_limit(&limiter, &(MoTechAudioMix){many, 1, good, 1}, &stats), 1);
    CHECK_NEAR(good[1], MOTECH_AUDIO_CEILING, 1e-6);
}

static void test_pcm16(void) {
    const float mix[] = {0.0f,  1.0f / 32768.0f,      -0.6f / 32768.0f,     1.0f, -1.0f, 2.0f,
                         -3.0f, MOTECH_AUDIO_CEILING, -MOTECH_AUDIO_CEILING};
    const int16_t expected[] = {0, 1, -1, 32767, -32768, 32767, -32768, 27570, -27570};
    constexpr size_t COUNT = sizeof(expected) / sizeof(expected[0]);
    int16_t out[COUNT];
    CHECK_EQ(motech_audio_to_pcm16(mix, out, COUNT), (int)COUNT);
    for (size_t i = 0; i < COUNT; i++) {
        CHECK_EQ(out[i], expected[i]);
    }
    out[0] = 7;
    const float bad[] = {0.5f, INFINITY};
    CHECK_EQ(motech_audio_to_pcm16(bad, out, 2), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_audio_to_pcm16(nullptr, out, 1), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_audio_to_pcm16(mix, nullptr, 1), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_audio_to_pcm16(mix, out, (size_t)INT_MAX + 1), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_audio_to_pcm16(nullptr, nullptr, 0), 0);
    CHECK_EQ(out[0], 7);
}

/*
 * The whole chain. A centred 60 Hz tone at full scale leaves the crossfeed at up to 1.08 with its
 * shape. With music on top the sum passes the ceiling, and no 16 bit sample is cut.
 */
static void test_crossfeed_never_clips(void) {
    static float placed[2 * WAVE], music[2 * WAVE], sum[2 * WAVE], out[2 * WAVE];
    static int16_t device[2 * WAVE];
    MoTechSpatialOutput *stage = nullptr;
    CHECK_EQ(motech_spatial_output_create(MOTECH_SPEAKERS_HEADPHONES, RATE, &stage), MOTECH_OK);
    fill_wave(placed, 1.0);
    fill_wave(music, 1.0);
    CHECK_EQ(motech_spatial_output_apply(stage, placed, placed, WAVE), (int)WAVE);
    motech_spatial_output_destroy(stage);
    float peak = 0.0f;
    for (size_t i = 0; i < 2 * WAVE; i++) {
        peak = fmaxf(peak, fabsf(placed[i]));
        sum[i] = (placed[i] + music[i]) * HALF;
    }
    CHECK(peak > 1.07f && peak < 1.0801f);

    const float *buses[] = {placed, music};
    MoTechAudioLimiter limiter = started(2);
    MoTechAudioStats stats = {0};
    CHECK_EQ(motech_audio_limit(&limiter, &(MoTechAudioMix){buses, 2, out, WAVE}, &stats),
             (int)WAVE);
    CHECK(stats.sum_peak > 1.0f);
    CHECK(stats.limiter_touches > 0u);
    check_shape(sum, out, MOTECH_AUDIO_CEILING / stats.sum_peak);
    CHECK_EQ(motech_audio_to_pcm16(out, device, 2 * WAVE), (int)(2 * WAVE));
    int highest = 0;
    for (size_t i = 0; i < 2 * WAVE; i++) {
        int size = device[i] < 0 ? -device[i] : device[i];
        highest = size > highest ? size : highest;
    }
    CHECK_EQ(highest, 27570);
}

int main(void) {
    test_begin();
    test_quiet_passes();
    test_hold_and_recover();
    test_wave_keeps_its_shape();
    test_surround();
    test_huge_sum();
    test_limiter_init();
    test_single_bus_headroom();
    test_ceiling_is_configured();
    test_limiter_refusals();
    test_pcm16();
    test_crossfeed_never_clips();
    return test_finish();
}
