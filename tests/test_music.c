/* The music transport, on samples in memory. */
#include <stdlib.h>

#include "check.h"
#include "motech/music.h"

/* At 8000 Hz the shortest ramp is 40 frames. */
enum : uint32_t { RATE = 8000, DECLICK = 40, SONG = 100, LOOP_START = 30, BLOCK = 1024 };

static int16_t g_ramp[SONG];
static int16_t g_high[SONG];
static int16_t g_low[SONG];
static int16_t g_third[SONG];
static MoTechPcm g_ramp_pcm = {g_ramp, SONG, 1, RATE};
static MoTechPcm g_high_pcm = {g_high, SONG, 1, RATE};
static MoTechPcm g_low_pcm = {g_low, SONG, 1, RATE};
static MoTechPcm g_third_pcm = {g_third, SONG, 1, RATE};

static MoTechMusicTrack looped(const MoTechPcm *pcm) {
    return (MoTechMusicTrack){pcm, 0, SONG, true};
}

static void fill(void) {
    for (uint32_t i = 0; i < SONG; i++) {
        g_ramp[i] = (int16_t)(1000 + i);
        g_high[i] = 8000;
        g_low[i] = -8000;
        g_third[i] = 4000;
    }
}

static MoTechMusic started(void) {
    MoTechMusic music = {0};
    CHECK_EQ(motech_music_init(&music, RATE), MOTECH_OK);
    return music;
}

/* Mixes and returns the left side. The right side of a mono song is the same. */
static const int32_t *pull(MoTechMusic *music, size_t frames) {
    static int32_t sum[BLOCK * 2];
    static int32_t left[BLOCK];
    memset(sum, 0, sizeof sum);
    CHECK_EQ(motech_music_mix(music, sum, frames, 1.0f), (int)frames);
    for (size_t i = 0; i < frames; i++) {
        CHECK_EQ(sum[i * 2], sum[i * 2 + 1]);
        left[i] = sum[i * 2];
    }
    return left;
}

/* The largest step between two neighbour frames, from `previous` on. */
static int32_t largest_jump(const int32_t *out, size_t frames, int32_t previous) {
    int32_t largest = 0;
    for (size_t i = 0; i < frames; i++) {
        int32_t jump = abs(out[i] - previous);
        largest = jump > largest ? jump : largest;
        previous = out[i];
    }
    return largest;
}

/* The source frame of output frame i of a loop from `start` to SONG at a rate of up over down. */
static size_t expected_frame(size_t i, size_t up, size_t down, size_t start) {
    size_t at = i * up / down;
    return at < SONG ? at : start + (at - SONG) % (SONG - start);
}

/* Many song ends at the same and at a resampled rate, every frame after the fade in compared. */
static void loop_wraps(uint32_t source_rate, size_t up, size_t down) {
    MoTechPcm pcm = g_ramp_pcm;
    pcm.sample_rate = source_rate;
    MoTechMusic music = started();
    MoTechMusicTrack track = {&pcm, LOOP_START, SONG, true};
    CHECK_EQ(motech_music_play(&music, &track, 0), MOTECH_OK);
    size_t wrong = 0;
    for (size_t done = 0; done < (size_t)BLOCK * 8; done += BLOCK) {
        const int32_t *out = pull(&music, BLOCK);
        for (size_t i = 0; i < BLOCK; i++) {
            size_t n = done + i;
            int32_t want = g_ramp[expected_frame(n, up, down, LOOP_START)];
            wrong += n >= DECLICK && out[i] != want ? 1u : 0u;
        }
    }
    CHECK_EQ(wrong, 0);
    CHECK_EQ(motech_music_position(&music),
             expected_frame((size_t)BLOCK * 8, up, down, LOOP_START));
}

static void one_shot_ends(void) {
    MoTechMusic music = started();
    MoTechMusicTrack once = {&g_high_pcm, 0, 0, false};
    CHECK_EQ(motech_music_play(&music, &once, 0), MOTECH_OK);
    const int32_t *out = pull(&music, SONG + 10);
    CHECK_EQ(out[SONG - 1], 8000);
    CHECK_EQ(out[SONG], 0);
    CHECK(motech_music_current(&music) == nullptr);
    CHECK_EQ(motech_music_play(&music, &once, 0), MOTECH_OK);
    CHECK(motech_music_current(&music) == &g_high_pcm);
}

/* The same song asked for again and again is one copy that goes on. */
static void repeated_play_is_one_copy(void) {
    MoTechMusic music = started();
    MoTechMusicTrack track = looped(&g_high_pcm);
    size_t louder = 0;
    for (int i = 0; i < 50; i++) {
        CHECK_EQ(motech_music_play(&music, &track, 0), MOTECH_OK);
        const int32_t *out = pull(&music, 7);
        for (size_t f = 0; f < 7; f++) {
            louder += out[f] > 8000 ? 1u : 0u;
        }
    }
    CHECK_EQ(louder, 0);
    CHECK_EQ(motech_music_position(&music), 50 * 7 % SONG);
    CHECK_EQ(pull(&music, 1)[0], 8000);
}

/* Back and forth between two songs never adds a second copy of one of them. */
static void rapid_replace(void) {
    MoTechMusic music = started();
    MoTechMusicTrack a = looped(&g_high_pcm);
    MoTechMusicTrack b = looped(&g_third_pcm);
    CHECK_EQ(motech_music_play(&music, &a, 0), MOTECH_OK);
    (void)pull(&music, DECLICK);
    int32_t previous = 8000;
    int32_t peak = 0;
    for (int i = 0; i < 100; i++) {
        CHECK_EQ(motech_music_play(&music, i % 2 == 0 ? &b : &a, 400), MOTECH_OK);
        const int32_t *out = pull(&music, 5);
        CHECK(largest_jump(out, 5, previous) <= 100);
        previous = out[4];
        for (size_t f = 0; f < 5; f++) {
            peak = out[f] > peak ? out[f] : peak;
        }
    }
    CHECK(peak <= 8001);
    CHECK(motech_music_current(&music) == &g_high_pcm);
    const int32_t *out = pull(&music, 500);
    CHECK_EQ(out[499], 8000);
}

/* Three songs in turn cut the oldest with a ramp, so no frame jumps. */
static void third_song_has_no_click(void) {
    MoTechMusic music = started();
    MoTechMusicTrack songs[] = {looped(&g_high_pcm), looped(&g_low_pcm), looped(&g_third_pcm)};
    int32_t previous = 0;
    int32_t largest = 0;
    for (int i = 0; i < 30; i++) {
        CHECK_EQ(motech_music_play(&music, &songs[i % 3], 0), MOTECH_OK);
        const int32_t *out = pull(&music, 13);
        int32_t jump = largest_jump(out, 13, previous);
        largest = jump > largest ? jump : largest;
        previous = out[12];
    }
    /* Three ramps of 8000 over 40 frames at once. */
    CHECK(largest <= 3 * 2 * 8000 / (int)DECLICK);
}

static void crossfade_and_stop(void) {
    MoTechMusic music = started();
    MoTechMusicTrack a = looped(&g_high_pcm);
    MoTechMusicTrack b = looped(&g_low_pcm);
    CHECK_EQ(motech_music_play(&music, &a, 0), MOTECH_OK);
    (void)pull(&music, DECLICK);
    CHECK_EQ(motech_music_play(&music, &b, 400), MOTECH_OK);
    const int32_t *out = pull(&music, 401);
    CHECK(abs(out[199]) <= 2);
    CHECK_EQ(out[400], -8000);
    CHECK(largest_jump(out, 401, 8000) <= 41);
    CHECK_EQ(motech_music_stop(&music, 200), MOTECH_OK);
    CHECK(motech_music_current(&music) == nullptr);
    CHECK(motech_music_uses(&music, &g_low_pcm));
    CHECK(!motech_music_uses(&music, &g_high_pcm));
    out = pull(&music, 201);
    CHECK_NEAR(out[99], -4000, 2);
    CHECK_EQ(out[200], 0);
    CHECK(!motech_music_uses(&music, &g_low_pcm));
    CHECK_EQ(motech_music_stop(&music, 0), MOTECH_OK);
    CHECK_EQ(pull(&music, 1)[0], 0);
}

static void hold_keeps_the_place(void) {
    MoTechMusic music = started();
    MoTechMusicTrack track = {&g_ramp_pcm, LOOP_START, SONG, true};
    CHECK_EQ(motech_music_play(&music, &track, 0), MOTECH_OK);
    (void)pull(&music, 50);
    CHECK_EQ(motech_music_hold(&music, true), MOTECH_OK);
    const int32_t *out = pull(&music, 200);
    CHECK(largest_jump(out, 200, 1049) <= 60);
    CHECK_EQ(out[199], 0);
    size_t place = motech_music_position(&music);
    CHECK_EQ(place, 50 + DECLICK);
    CHECK_EQ(motech_music_hold(&music, false), MOTECH_OK);
    out = pull(&music, DECLICK + 1);
    CHECK(largest_jump(out, DECLICK + 1, 0) <= 60);
    CHECK_EQ(out[DECLICK], g_ramp[expected_frame(place + DECLICK, 1, 1, LOOP_START)]);
}

/* The mixer plays its transport under the music volume, through a gameplay hold. */
static void mixer_plays_it(void) {
    MoTechSoftMixer *mixer = motech_soft_mixer_create(RATE, nullptr);
    CHECK(mixer != nullptr);
    if (mixer == nullptr) {
        return;
    }
    const MoTechAudioApi *api = motech_soft_mixer_api(mixer);
    MoTechMusicTrack track = looped(&g_high_pcm);
    CHECK_EQ(motech_music_play(motech_soft_mixer_music(mixer), &track, 0), MOTECH_OK);
    CHECK_EQ(api->set_gameplay_hold(api->self, true), MOTECH_OK);
    static int16_t out[BLOCK * 2];
    CHECK_EQ(api->mix_frames(api->self, out, BLOCK), (int)BLOCK);
    CHECK_EQ(out[BLOCK * 2 - 1], 8000);
    CHECK_EQ(motech_soft_mixer_active_voices(mixer), 0);
    motech_soft_mixer_destroy(mixer);
    CHECK(motech_soft_mixer_music(nullptr) == nullptr);
}

static void refusals(void) {
    MoTechMusic music = {0};
    int32_t sum[2] = {7, 7};
    MoTechMusicTrack track = looped(&g_high_pcm);
    CHECK_EQ(motech_music_play(&music, &track, 0), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_music_mix(&music, sum, 1, 1.0f), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_music_init(&music, 1), MOTECH_ERR_INVALID);
    music = started();
    MoTechMusicTrack bad[] = {{&g_high_pcm, 0, 0, true},
                              {&g_high_pcm, 50, 50, true},
                              {&g_high_pcm, 0, SONG + 1, true},
                              {&g_high_pcm, 0, SONG, false},
                              {nullptr, 0, 0, false}};
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        CHECK_EQ(motech_music_play(&music, &bad[i], 0), MOTECH_ERR_INVALID);
    }
    CHECK(motech_music_current(&music) == nullptr);
    CHECK_EQ(motech_music_mix(&music, sum, 1, NAN), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_music_mix(&music, nullptr, 1, 1.0f), MOTECH_ERR_INVALID);
    CHECK_EQ(sum[0], 7);
}

int main(void) {
    test_begin();
    fill();
    loop_wraps(RATE, 1, 1);
    loop_wraps(RATE * 3 / 2, 3, 2);
    loop_wraps(5333, 5333, RATE);
    one_shot_ends();
    repeated_play_is_one_copy();
    rapid_replace();
    third_song_has_no_click();
    crossfade_and_stop();
    hold_keeps_the_place();
    mixer_plays_it();
    refusals();
    return test_finish();
}
