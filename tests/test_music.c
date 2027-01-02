/* The music transport, on samples in memory and on a small synthesizer. */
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
    return (MoTechMusicTrack){.pcm = pcm, .loop_end = SONG, .loop = true};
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
    MoTechMusicTrack track = {
        .pcm = &pcm, .loop_start = LOOP_START, .loop_end = SONG, .loop = true};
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
    MoTechMusicTrack once = {.pcm = &g_high_pcm};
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
    MoTechMusicTrack track = {
        .pcm = &g_ramp_pcm, .loop_start = LOOP_START, .loop_end = SONG, .loop = true};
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
    MoTechSoftMixer *mixer = motech_soft_mixer_create(RATE, nullptr, MOTECH_AUDIO_CEILING);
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
    MoTechMusicTrack bad[] = {{.pcm = &g_high_pcm, .loop = true},
                              {.pcm = &g_high_pcm, .loop_start = 50, .loop_end = 50, .loop = true},
                              {.pcm = &g_high_pcm, .loop_end = SONG + 1, .loop = true},
                              {.pcm = &g_high_pcm, .loop_end = SONG},
                              {.pcm = nullptr}};
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        CHECK_EQ(motech_music_play(&music, &bad[i], 0), MOTECH_ERR_INVALID);
    }
    CHECK(motech_music_current(&music) == nullptr);
    CHECK_EQ(motech_music_mix(&music, sum, 1, NAN), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_music_mix(&music, nullptr, 1, 1.0f), MOTECH_ERR_INVALID);
    CHECK_EQ(sum[0], 7);
}

/* The old song fades to silence and the new one starts at its first frame in that very frame. */
static void after_waits_for_silence(void) {
    MoTechMusic music = started();
    MoTechMusicTrack a = looped(&g_high_pcm);
    MoTechMusicTrack b = looped(&g_ramp_pcm);
    CHECK_EQ(motech_music_play(&music, &a, 0), MOTECH_OK);
    (void)pull(&music, DECLICK);
    CHECK_EQ(motech_music_play_after(&music, &b, 400), MOTECH_OK);
    CHECK(motech_music_current(&music) == &g_ramp_pcm);
    const int32_t *out = pull(&music, 200);
    CHECK(largest_jump(out, 200, 8000) <= 21);
    CHECK_NEAR(out[199], 4000, 2);
    CHECK_EQ(motech_music_play_after(&music, &b, 400), MOTECH_OK);
    CHECK_EQ(motech_music_play(&music, &b, 400), MOTECH_OK);
    CHECK_EQ(motech_music_position(&music), 0);
    CHECK(motech_music_uses(&music, &g_high_pcm));
    out = pull(&music, 199);
    CHECK_NEAR(out[198], 20, 1);
    CHECK_EQ(motech_music_position(&music), 0);
    out = pull(&music, SONG);
    CHECK(!motech_music_uses(&music, &g_high_pcm));
    CHECK_EQ(out[0], 1000 / (int)DECLICK);
    size_t wrong = 0;
    for (size_t i = DECLICK - 1; i < SONG; i++) {
        wrong += out[i] != g_ramp[i] ? 1u : 0u;
    }
    CHECK_EQ(wrong, 0);
}

static int32_t lowest(const int32_t *out, size_t frames) {
    int32_t low = INT32_MAX;
    for (size_t i = 0; i < frames; i++) {
        low = out[i] < low ? out[i] : low;
    }
    return low;
}

/* A song that waits is dropped unheard by the next one, by the old one and by a stop. */
static void after_drops_what_waits(void) {
    MoTechMusic music = started();
    MoTechMusicTrack high = looped(&g_high_pcm);
    MoTechMusicTrack low = looped(&g_low_pcm);
    MoTechMusicTrack third = looped(&g_third_pcm);
    CHECK_EQ(motech_music_play_after(&music, &high, 200), MOTECH_OK);
    CHECK_EQ(pull(&music, DECLICK)[DECLICK - 1], 8000);
    CHECK_EQ(motech_music_play_after(&music, &low, 200), MOTECH_OK);
    CHECK(lowest(pull(&music, 50), 50) > 0);
    CHECK_EQ(motech_music_play_after(&music, &third, 400), MOTECH_OK);
    CHECK(!motech_music_uses(&music, &g_low_pcm));
    const int32_t *out = pull(&music, 150);
    CHECK(lowest(out, 150) > 0);
    CHECK_EQ(out[149], 4000 / (int)DECLICK);
    (void)pull(&music, DECLICK);

    CHECK_EQ(motech_music_play_after(&music, &low, 400), MOTECH_OK);
    (void)pull(&music, 100);
    CHECK_EQ(motech_music_play_after(&music, &third, 400), MOTECH_OK);
    CHECK(motech_music_current(&music) == &g_third_pcm);
    CHECK(!motech_music_uses(&music, &g_low_pcm));
    out = pull(&music, 400);
    CHECK(lowest(out, 400) >= 2990);
    CHECK_EQ(out[399], 4000);

    CHECK_EQ(motech_music_play_after(&music, &low, 200), MOTECH_OK);
    CHECK_EQ(motech_music_stop(&music, 0), MOTECH_OK);
    CHECK(motech_music_current(&music) == nullptr);
    out = pull(&music, 201);
    CHECK_EQ(lowest(out, 201), 0);
    CHECK_EQ(out[200], 0);
}

/* A song of two voices. Each one loops at its own mark. */
enum : size_t { VOICES = 2 };
static const size_t VOICE_START[VOICES] = {10, 5};
static const size_t VOICE_END[VOICES] = {70, 33};

typedef struct Synth {
    MoTechMusicSource source;
    size_t at[VOICES];
    uint64_t next;   /* the frame that the next call must ask for */
    uint64_t length; /* 0 for a song without end */
    uint32_t calls;
    uint32_t starts;
    uint32_t wrong;   /* calls that asked for other frames */
    uint32_t fail_at; /* the call that fails, 0 for none */
    int fail_with;
    bool loud;
} Synth;

/* One frame of left, right and send out of the places of both voices. */
static void voice_frame(size_t a, size_t b, int32_t out[3]) {
    out[0] = 2000 + 2 * (int32_t)a;
    out[1] = -3000 - 2 * (int32_t)b;
    out[2] = 600 + 2 * (int32_t)(a + b);
}

/* The place of a voice at frame n of the song. */
static size_t voice_place(size_t voice, size_t n) {
    size_t span = VOICE_END[voice] - VOICE_START[voice];
    return n < VOICE_END[voice] ? n : VOICE_START[voice] + (n - VOICE_END[voice]) % span;
}

static int synth_render(void *self, const MoTechMusicBlock *block) {
    Synth *s = (Synth *)self;
    if (block->starts) {
        s->starts++;
        s->next = block->frame;
        for (size_t v = 0; v < VOICES; v++) {
            s->at[v] = voice_place(v, (size_t)block->frame);
        }
    }
    bool asked = block->frame == s->next && block->frames == MOTECH_MUSIC_RENDER_FRAMES;
    s->wrong += asked && block->sample_rate == RATE ? 0u : 1u;
    s->calls++;
    if (s->calls == s->fail_at) {
        block->send[3] = s->loud ? -MOTECH_MUSIC_SAMPLE_MAX - 1 : 0;
        return s->fail_with;
    }
    uint64_t left = s->length != 0 ? s->length - s->next : block->frames;
    size_t count = left < block->frames ? (size_t)left : block->frames;
    for (size_t i = 0; i < count; i++) {
        int32_t frame[3];
        voice_frame(s->at[0], s->at[1], frame);
        block->stereo[i * 2] += frame[0];
        block->stereo[i * 2 + 1] += frame[1];
        block->send[i] += frame[2];
        for (size_t v = 0; v < VOICES; v++) {
            s->at[v]++;
            s->at[v] = s->at[v] == VOICE_END[v] ? VOICE_START[v] : s->at[v];
        }
    }
    s->next += count;
    return (int)count;
}

static void synth_open(Synth *s, uint64_t length) {
    *s = (Synth){.source = {.table = MOTECH_TABLE_HEADER(MoTechMusicSource),
                            .self = s,
                            .render = synth_render},
                 .length = length};
}

static MoTechMusicTrack live(const Synth *s) {
    return (MoTechMusicTrack){.source = &s->source};
}

typedef struct Mixed {
    int32_t sum[BLOCK * 2];
    int32_t send[BLOCK];
} Mixed;

static const Mixed *pull_send(MoTechMusic *music, size_t frames, float gain, int expected) {
    static Mixed mixed;
    mixed = (Mixed){0};
    CHECK_EQ(motech_music_mix_send(music, mixed.sum, mixed.send, frames, gain), expected);
    return &mixed;
}

/* True when frame i of a mix is frame n of the song, computed without the state of the synth. */
static bool is_song_frame(const Mixed *mixed, size_t i, size_t n, int32_t divisor) {
    size_t at[VOICES];
    for (size_t v = 0; v < VOICES; v++) {
        at[v] = voice_place(v, n);
    }
    int32_t want[3];
    voice_frame(at[0], at[1], want);
    bool dry = mixed->sum[i * 2] == want[0] / divisor && mixed->sum[i * 2 + 1] == want[1] / divisor;
    return dry && mixed->send[i] == want[2] / divisor;
}

/* Each voice wraps at its own frame, whatever number of frames the host pulls at a time. */
static void live_loops_wrap(size_t cut, float gain, int32_t divisor) {
    Synth synth;
    synth_open(&synth, 0);
    MoTechMusic music = started();
    MoTechMusicTrack track = live(&synth);
    CHECK_EQ(motech_music_play(&music, &track, 0), MOTECH_OK);
    CHECK(motech_music_current(&music) == nullptr);
    CHECK(motech_music_current_source(&music) == &synth.source);
    size_t wrong = 0;
    size_t done = 0;
    while (done < 1000) {
        const Mixed *mixed = pull_send(&music, cut, gain, (int)cut);
        for (size_t i = 0; i < cut; i++) {
            size_t n = done + i;
            wrong += n >= DECLICK && !is_song_frame(mixed, i, n, divisor) ? 1u : 0u;
        }
        done += cut;
        CHECK_EQ(motech_music_play(&music, &track, 0), MOTECH_OK);
    }
    CHECK_EQ(wrong, 0);
    CHECK_EQ(synth.wrong, 0);
    CHECK_EQ(synth.starts, 1);
    CHECK_EQ(synth.calls, (done + MOTECH_MUSIC_RENDER_FRAMES - 1) / MOTECH_MUSIC_RENDER_FRAMES);
    CHECK_EQ(motech_music_position(&music), done);
}

/* The send changes nothing in the dry mix, and a finished song sends nothing. */
static void send_is_optional(void) {
    Synth one;
    Synth two;
    synth_open(&one, 0);
    synth_open(&two, 0);
    MoTechMusic with = started();
    MoTechMusic without = started();
    MoTechMusicTrack a = live(&one);
    MoTechMusicTrack b = live(&two);
    CHECK_EQ(motech_music_play(&with, &a, 0), MOTECH_OK);
    CHECK_EQ(motech_music_play(&without, &b, 0), MOTECH_OK);
    static int32_t sum[BLOCK * 2];
    const Mixed *mixed = pull_send(&with, 300, 1.0f, 300);
    CHECK_EQ(motech_music_mix(&without, sum, 300, 1.0f), 300);
    CHECK(memcmp(sum, mixed->sum, sizeof(int32_t) * 600) == 0);

    MoTechMusicTrack samples = looped(&g_high_pcm);
    CHECK_EQ(motech_music_play(&with, &samples, 0), MOTECH_OK);
    mixed = pull_send(&with, DECLICK + 1, 1.0f, DECLICK + 1);
    CHECK(mixed->send[DECLICK / 2] > 0);
    CHECK_EQ(mixed->send[DECLICK], 0);
    CHECK_EQ(mixed->sum[(size_t)DECLICK * 2], 8000);
}

/* A short block ends the song after its last frame, and the next play starts it over. */
static void live_song_ends(size_t length) {
    Synth synth;
    synth_open(&synth, length);
    MoTechMusic music = started();
    MoTechMusicTrack track = live(&synth);
    CHECK_EQ(motech_music_play(&music, &track, 0), MOTECH_OK);
    const Mixed *mixed = pull_send(&music, length + 10, 1.0f, (int)length + 10);
    CHECK(is_song_frame(mixed, length - 1, length - 1, 1));
    CHECK_EQ(mixed->sum[length * 2], 0);
    CHECK_EQ(mixed->send[length], 0);
    CHECK(motech_music_current_source(&music) == nullptr);
    CHECK(!motech_music_uses_source(&music, &synth.source));
    CHECK_EQ(motech_music_play(&music, &track, 0), MOTECH_OK);
    mixed = pull_send(&music, DECLICK + 1, 1.0f, DECLICK + 1);
    CHECK(is_song_frame(mixed, DECLICK, DECLICK, 1));
    CHECK_EQ(synth.starts, 2);
    CHECK_EQ(synth.wrong, 0);
}

static void live_hold_asks_for_nothing(void) {
    Synth synth;
    synth_open(&synth, 0);
    MoTechMusic music = started();
    MoTechMusicTrack track = live(&synth);
    CHECK_EQ(motech_music_play(&music, &track, 0), MOTECH_OK);
    (void)pull_send(&music, 50, 1.0f, 50);
    CHECK_EQ(motech_music_hold(&music, true), MOTECH_OK);
    const Mixed *mixed = pull_send(&music, 500, 1.0f, 500);
    CHECK_EQ(mixed->send[499], 0);
    CHECK_EQ(motech_music_position(&music), 50 + DECLICK);
    CHECK_EQ(synth.calls, 2);
    CHECK_EQ(motech_music_hold(&music, false), MOTECH_OK);
    mixed = pull_send(&music, DECLICK + 1, 1.0f, DECLICK + 1);
    CHECK(is_song_frame(mixed, DECLICK, 50 + DECLICK * 2, 1));
}

/* The second block fails. Its song ramps out, every frame is mixed and the failure is told once. */
static void live_failure(int fail_with, bool loud, int expected) {
    Synth synth;
    synth_open(&synth, 0);
    synth.fail_at = 2;
    synth.fail_with = fail_with;
    synth.loud = loud;
    MoTechMusic music = started();
    MoTechMusicTrack track = live(&synth);
    CHECK_EQ(motech_music_play(&music, &track, 0), MOTECH_OK);
    int32_t previous = pull_send(&music, 64, 1.0f, 64)->sum[(size_t)63 * 2];
    const Mixed *mixed = pull_send(&music, 100, 1.0f, expected);
    int32_t left[100];
    for (size_t i = 0; i < 100; i++) {
        left[i] = mixed->sum[i * 2];
    }
    CHECK(largest_jump(left, 100, previous) <= previous / (int)DECLICK + 1);
    CHECK(left[DECLICK / 2] > 0);
    CHECK_EQ(left[99], 0);
    CHECK(!motech_music_uses_source(&music, &synth.source));
    (void)pull_send(&music, 10, 1.0f, 10);
    CHECK_EQ(synth.calls, 2);
}

/* The new source is not asked before the old one is silent, and the old one not after. */
static void after_waits_for_a_source(void) {
    Synth old;
    Synth next;
    synth_open(&old, 0);
    synth_open(&next, 0);
    MoTechMusic music = started();
    MoTechMusicTrack a = live(&old);
    MoTechMusicTrack b = live(&next);
    CHECK_EQ(motech_music_play(&music, &a, 0), MOTECH_OK);
    (void)pull_send(&music, 100, 1.0f, 100);
    CHECK_EQ(motech_music_play_after(&music, &b, 130), MOTECH_OK);
    CHECK(motech_music_current_source(&music) == &next.source);
    const Mixed *mixed = pull_send(&music, 129, 1.0f, 129);
    CHECK(mixed->send[127] > 0);
    CHECK_EQ(next.calls, 0);
    CHECK(motech_music_uses_source(&music, &old.source));
    mixed = pull_send(&music, 300, 1.0f, 300);
    CHECK(!motech_music_uses_source(&music, &old.source));
    CHECK_EQ(old.calls, 4);
    CHECK_EQ(old.wrong + next.wrong, 0);
    size_t wrong = 0;
    for (size_t i = DECLICK; i < 300; i++) {
        wrong += is_song_frame(mixed, i, i, 1) ? 0u : 1u;
    }
    CHECK_EQ(wrong, 0);
}

/* A level holds, and 0 ends the song: nothing renders it and the next play starts it over. */
static void fade_to_a_level(void) {
    MoTechMusic music = started();
    CHECK(!motech_music_active(&music));
    MoTechMusicTrack a = looped(&g_high_pcm);
    CHECK_EQ(motech_music_play(&music, &a, 0), MOTECH_OK);
    (void)pull(&music, DECLICK);
    CHECK_EQ(motech_music_fade(&music, 0.25f, 300), MOTECH_OK);
    const int32_t *out = pull(&music, 400);
    CHECK_NEAR(out[149], 5000, 2);
    CHECK_EQ(out[299], 2000);
    CHECK_EQ(out[399], 2000);
    CHECK_EQ(motech_music_play(&music, &a, 0), MOTECH_OK);
    CHECK_EQ(motech_music_fade(&music, 0.5f, 0), MOTECH_OK);
    out = pull(&music, DECLICK);
    CHECK(largest_jump(out, DECLICK, 2000) <= 2000 / (int)DECLICK + 1);
    CHECK_EQ(out[DECLICK - 1], 4000);

    CHECK_EQ(motech_music_fade(&music, 0.0f, 100), MOTECH_OK);
    CHECK_NEAR(pull(&music, 99)[98], 40, 1);
    CHECK(motech_music_active(&music));
    CHECK_EQ(pull(&music, 1)[0], 0);
    CHECK(!motech_music_active(&music));
    CHECK(motech_music_current(&music) == nullptr);
    CHECK_EQ(motech_music_fade(&music, 1.0f, 0), MOTECH_OK);
    CHECK_EQ(pull(&music, 1)[0], 0);

    Synth synth;
    synth_open(&synth, 0);
    MoTechMusicTrack b = live(&synth);
    CHECK_EQ(motech_music_play(&music, &b, 0), MOTECH_OK);
    (void)pull_send(&music, 50, 1.0f, 50);
    CHECK_EQ(motech_music_fade(&music, 0.0f, 40), MOTECH_OK);
    (void)pull_send(&music, 1000, 1.0f, 1000);
    CHECK_EQ(synth.calls, 2);
    CHECK_EQ(motech_music_play(&music, &b, 0), MOTECH_OK);
    CHECK(is_song_frame(pull_send(&music, 60, 1.0f, 60), 59, 59, 1));
    CHECK_EQ(synth.starts, 2);
}

/* A fade while a song waits is for that song, and the old one goes on fading out. */
static void fade_while_waiting(void) {
    MoTechMusic music = started();
    MoTechMusicTrack high = looped(&g_high_pcm);
    MoTechMusicTrack third = looped(&g_third_pcm);
    CHECK_EQ(motech_music_play(&music, &high, 0), MOTECH_OK);
    (void)pull(&music, DECLICK);
    CHECK_EQ(motech_music_play_after(&music, &third, 200), MOTECH_OK);
    CHECK_EQ(motech_music_fade(&music, 0.5f, 400), MOTECH_OK);
    const int32_t *out = pull(&music, 300);
    CHECK_NEAR(out[99], 4000, 2);
    CHECK_EQ(out[199 + DECLICK - 1], 2000);
    CHECK_EQ(out[299], 2000);
    CHECK_EQ(motech_music_play_after(&music, &high, 200), MOTECH_OK);
    CHECK_EQ(motech_music_fade(&music, 0.0f, 0), MOTECH_OK);
    CHECK(!motech_music_uses(&music, &g_high_pcm));
    CHECK(motech_music_active(&music));
    CHECK_EQ(pull(&music, 200)[199], 0);
    CHECK(!motech_music_active(&music));
    CHECK_EQ(motech_music_fade(&music, 1.5f, 0), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_music_fade(&music, -0.5f, 0), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_music_fade(&music, NAN, 0), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_music_fade(nullptr, 1.0f, 0), MOTECH_ERR_INVALID);
}

/* Every way out of the transport gives the source back once, and no source that still plays. */
static void drain_returns_sources(void) {
    MoTechMusicDrain *drain = motech_music_drain_create();
    CHECK(drain != nullptr);
    if (drain == nullptr) {
        return;
    }
    Synth synths[4];
    MoTechMusicTrack tracks[4];
    for (size_t i = 0; i < 4; i++) {
        synth_open(&synths[i], i == 0 ? 100 : 0);
        tracks[i] = live(&synths[i]);
    }
    MoTechMusic music = started();
    CHECK_EQ(motech_music_set_drain(&music, drain), MOTECH_OK);
    CHECK_EQ(motech_music_set_drain(&music, drain), MOTECH_ERR_EXISTS);

    /* it ended */
    CHECK_EQ(motech_music_play(&music, &tracks[0], 0), MOTECH_OK);
    (void)pull_send(&music, 99, 1.0f, 99);
    CHECK(motech_music_drain_next(drain) == nullptr);
    (void)pull_send(&music, 1, 1.0f, 1);
    CHECK_EQ(motech_music_play(&music, &tracks[0], 0), MOTECH_ERR_EXISTS);
    const MoTechMusicSource *out = motech_music_drain_next(drain);
    CHECK(out == &synths[0].source && out->self == &synths[0]);
    CHECK(motech_music_drain_next(drain) == nullptr);

    /* one was dropped while it waited, one was cut and one faded out */
    CHECK_EQ(motech_music_play(&music, &tracks[1], 0), MOTECH_OK);
    (void)pull_send(&music, 50, 1.0f, 50);
    CHECK_EQ(motech_music_play_after(&music, &tracks[2], 200), MOTECH_OK);
    CHECK_EQ(motech_music_play(&music, &tracks[3], 200), MOTECH_OK);
    CHECK(motech_music_drain_next(drain) == &synths[2].source);
    CHECK_EQ(synths[2].calls, 0);
    (void)pull_send(&music, 50, 1.0f, 50);
    CHECK_EQ(motech_music_play(&music, &tracks[0], 200), MOTECH_OK);
    CHECK(motech_music_drain_next(drain) == &synths[1].source);
    CHECK_EQ(motech_music_play(&music, &tracks[3], 200), MOTECH_OK);
    CHECK(motech_music_drain_next(drain) == &synths[0].source);
    CHECK(motech_music_drain_next(drain) == nullptr);
    CHECK_EQ(motech_music_stop(&music, 100), MOTECH_OK);
    (void)pull_send(&music, 99, 1.0f, 99);
    CHECK(motech_music_drain_next(drain) == nullptr);
    (void)pull_send(&music, 1, 1.0f, 1);
    CHECK(motech_music_drain_next(drain) == &synths[3].source);

    /* it failed */
    synths[1].fail_at = synths[1].calls + 1;
    synths[1].fail_with = MOTECH_ERR_IO;
    CHECK_EQ(motech_music_play(&music, &tracks[1], 0), MOTECH_OK);
    (void)pull_send(&music, 10, 1.0f, MOTECH_ERR_IO);
    CHECK(motech_music_drain_next(drain) == &synths[1].source);
    CHECK(motech_music_drain_next(drain) == nullptr);
    motech_music_drain_destroy(drain);
}

/* A drain that nobody empties refuses the next live song and loses none. */
static void drain_refuses_when_full(void) {
    MoTechMusicDrain *drain = motech_music_drain_create();
    CHECK(drain != nullptr);
    if (drain == nullptr) {
        return;
    }
    MoTechMusic music = started();
    CHECK_EQ(motech_music_set_drain(&music, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_music_set_drain(nullptr, drain), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_music_set_drain(&music, drain), MOTECH_OK);
    static Synth synths[MOTECH_MUSIC_DRAIN_SONGS + 1];
    for (size_t i = 0; i <= MOTECH_MUSIC_DRAIN_SONGS; i++) {
        synth_open(&synths[i], 0);
        MoTechMusicTrack track = live(&synths[i]);
        bool room = i < MOTECH_MUSIC_DRAIN_SONGS;
        CHECK_EQ(motech_music_play(&music, &track, 0), room ? MOTECH_OK : MOTECH_ERR_FULL);
    }
    CHECK(motech_music_current_source(&music) == &synths[MOTECH_MUSIC_DRAIN_SONGS - 1].source);
    MoTechMusicTrack samples = looped(&g_high_pcm);
    CHECK_EQ(motech_music_play(&music, &samples, 0), MOTECH_OK);
    for (size_t i = 0; i < MOTECH_MUSIC_DRAIN_SONGS; i++) {
        CHECK(motech_music_drain_next(drain) == &synths[i].source);
    }
    CHECK(motech_music_drain_next(drain) == nullptr);
    MoTechMusicTrack last = live(&synths[MOTECH_MUSIC_DRAIN_SONGS]);
    CHECK_EQ(motech_music_play(&music, &last, 0), MOTECH_OK);
    CHECK(motech_music_drain_next(nullptr) == nullptr);
    CHECK(!motech_music_active(nullptr));
    motech_music_drain_destroy(drain);
    motech_music_drain_destroy(nullptr);
}

/* A gameplay hold leaves a live song playing, and its failure comes out of the mixer. */
static void mixer_plays_live(void) {
    MoTechSoftMixer *mixer = motech_soft_mixer_create(RATE, nullptr, MOTECH_AUDIO_CEILING);
    CHECK(mixer != nullptr);
    if (mixer == nullptr) {
        return;
    }
    Synth synth;
    synth_open(&synth, 0);
    synth.fail_at = 2;
    synth.fail_with = MOTECH_ERR_IO;
    const MoTechAudioApi *api = motech_soft_mixer_api(mixer);
    MoTechMusicTrack track = live(&synth);
    CHECK_EQ(motech_music_play(motech_soft_mixer_music(mixer), &track, 0), MOTECH_OK);
    static int16_t out[BLOCK * 2];
    CHECK_EQ(api->set_gameplay_hold(api->self, true), MOTECH_OK);
    CHECK_EQ(api->mix_frames(api->self, out, 64), 64);
    CHECK_EQ(out[(size_t)63 * 2], 2000 + 2 * 63);
    CHECK_EQ(api->mix_frames(api->self, out, BLOCK), MOTECH_ERR_IO);
    CHECK_EQ(out[BLOCK * 2 - 1], 0);
    CHECK_EQ(api->mix_frames(api->self, out, BLOCK), (int)BLOCK);
    motech_soft_mixer_destroy(mixer);
}

/* A live song that drives its own mixer again from inside a mix, as a second driver would. */
typedef struct Intruder {
    const MoTechAudioApi *mixing; /* the mixer that renders this song */
    const MoTechAudioApi *other;  /* a mixer of its own */
    int same_status;
    int other_status;
    int16_t same_out[2];
} Intruder;

static int intruder_render(void *self, const MoTechMusicBlock *block) {
    Intruder *in = (Intruder *)self;
    int16_t other_out[2];
    in->same_status = in->mixing->mix_frames(in->mixing->self, in->same_out, 1);
    in->other_status = in->other->mix_frames(in->other->self, other_out, 1);
    for (size_t i = 0; i < block->frames; i++) {
        block->stereo[i * 2] += 1234;
        block->stereo[i * 2 + 1] += 1234;
    }
    return (int)block->frames;
}

/* An overlapping mix of one mixer is refused and touches nothing. The running one goes on. */
static void mixer_has_one_driver(void) {
    MoTechSoftMixer *mixer = motech_soft_mixer_create(RATE, nullptr, MOTECH_AUDIO_CEILING);
    MoTechSoftMixer *other = motech_soft_mixer_create(RATE, nullptr, MOTECH_AUDIO_CEILING);
    CHECK(mixer != nullptr && other != nullptr);
    if (mixer != nullptr && other != nullptr) {
        const MoTechAudioApi *api = motech_soft_mixer_api(mixer);
        Intruder in = {.mixing = api,
                       .other = motech_soft_mixer_api(other),
                       .same_status = 1,
                       .same_out = {7, 7}};
        MoTechMusicSource source = {.table = MOTECH_TABLE_HEADER(MoTechMusicSource),
                                    .self = &in,
                                    .render = intruder_render};
        MoTechMusicTrack track = {.source = &source};
        CHECK_EQ(motech_music_play(motech_soft_mixer_music(mixer), &track, 0), MOTECH_OK);
        static int16_t out[BLOCK * 2];
        CHECK_EQ(api->mix_frames(api->self, out, BLOCK), (int)BLOCK);
        CHECK_EQ(in.same_status, MOTECH_ERR_CONTRACT);
        CHECK_EQ(in.same_out[0], 7);
        CHECK_EQ(in.same_out[1], 7);
        CHECK_EQ(in.other_status, 1);
        CHECK_EQ(out[BLOCK * 2 - 1], 1234);
        /* the song was not advanced twice, and the next call is taken */
        CHECK_EQ(motech_music_position(motech_soft_mixer_music(mixer)), BLOCK);
        CHECK_EQ(api->mix_frames(api->self, out, BLOCK), (int)BLOCK);
    }
    motech_soft_mixer_destroy(mixer);
    motech_soft_mixer_destroy(other);
}

static void live_refusals(void) {
    MoTechMusic music = started();
    Synth synth;
    synth_open(&synth, 0);
    MoTechMusicSource newer = synth.source;
    newer.table.abi_version += 1u << 16;
    MoTechMusicSource cut = synth.source;
    cut.table.struct_size = sizeof(MoTechTableHeader);
    MoTechMusicSource mute = synth.source;
    mute.render = nullptr;
    const struct {
        MoTechMusicTrack track;
        int status;
    } bad[] = {{{.source = &newer}, MOTECH_ERR_VERSION},
               {{.source = &cut}, MOTECH_ERR_CONTRACT},
               {{.source = &mute}, MOTECH_ERR_CONTRACT},
               {{.source = &synth.source, .pcm = &g_high_pcm}, MOTECH_ERR_INVALID},
               {{.source = &synth.source, .loop_end = SONG, .loop = true}, MOTECH_ERR_INVALID},
               {{.source = &synth.source, .loop_end = SONG}, MOTECH_ERR_INVALID}};
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        CHECK_EQ(motech_music_play(&music, &bad[i].track, 0), bad[i].status);
        CHECK_EQ(motech_music_play_after(&music, &bad[i].track, 0), bad[i].status);
    }
    CHECK(motech_music_current_source(&music) == nullptr);
    int32_t sum[2] = {7, 7};
    CHECK_EQ(motech_music_mix_send(&music, sum, nullptr, 1, 1.0f), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_music_mix_send(&music, nullptr, sum, 1, 1.0f), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_music_mix_send(&music, nullptr, nullptr, 0, 1.0f), 0);
    CHECK_EQ(sum[0], 7);
    CHECK_EQ(motech_music_play_after(nullptr, &bad[0].track, 0), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_music_play_after(&music, nullptr, 0), MOTECH_ERR_INVALID);
    CHECK(!motech_music_uses_source(&music, nullptr));
    CHECK(motech_music_current_source(nullptr) == nullptr);
}

/* A restored song goes on from its frame, wraps as always and starts there again. */
static void start_frame_restores(void) {
    MoTechMusic music = started();
    MoTechMusicTrack track = {.pcm = &g_ramp_pcm,
                              .loop_start = LOOP_START,
                              .loop_end = SONG,
                              .loop = true,
                              .start_frame = 90};
    CHECK_EQ(motech_music_play(&music, &track, 0), MOTECH_OK);
    CHECK_EQ(motech_music_position(&music), 90);
    const int32_t *out = pull(&music, 300);
    size_t wrong = 0;
    for (size_t i = DECLICK; i < 300; i++) {
        wrong += out[i] != g_ramp[expected_frame(90 + i, 1, 1, LOOP_START)] ? 1u : 0u;
    }
    CHECK_EQ(wrong, 0);
    size_t place = motech_music_position(&music);
    track.start_frame = 5; /* the same song, so it plays on */
    CHECK_EQ(motech_music_play(&music, &track, 0), MOTECH_OK);
    CHECK_EQ(motech_music_position(&music), place);

    MoTechMusicTrack once = {.pcm = &g_high_pcm, .start_frame = 40};
    CHECK_EQ(motech_music_play_after(&music, &once, 0), MOTECH_OK);
    CHECK_EQ(motech_music_position(&music), 40);
    (void)pull(&music, DECLICK - 1);
    out = pull(&music, 61);
    CHECK_EQ(out[59], 8000);
    CHECK_EQ(out[60], 0);
    CHECK_EQ(motech_music_play(&music, &once, 0), MOTECH_OK);
    CHECK_EQ(motech_music_position(&music), 40);

    MoTechMusic fresh = started();
    once.start_frame = SONG;
    CHECK_EQ(motech_music_play(&fresh, &once, 0), MOTECH_ERR_INVALID);
    track.loop_end = 80;
    track.start_frame = 80;
    CHECK_EQ(motech_music_play(&fresh, &track, 0), MOTECH_ERR_INVALID);
    CHECK(!motech_music_active(&fresh));
}

/* A live song is told where it starts, in its first call alone. */
static void live_start_frame(void) {
    Synth synth;
    synth_open(&synth, 0);
    MoTechMusic music = started();
    MoTechMusicTrack track = live(&synth);
    track.start_frame = 1000;
    CHECK_EQ(motech_music_play(&music, &track, 0), MOTECH_OK);
    const Mixed *mixed = pull_send(&music, 300, 1.0f, 300);
    size_t wrong = 0;
    for (size_t i = DECLICK; i < 300; i++) {
        wrong += is_song_frame(mixed, i, 1000 + i, 1) ? 0u : 1u;
    }
    CHECK_EQ(wrong, 0);
    CHECK_EQ(synth.starts, 1);
    CHECK_EQ(synth.wrong, 0);
    CHECK_EQ(motech_music_position(&music), 1300);
}

/* A stop of a held transport ends every song at once, and the next song plays on the release. */
static void stop_ends_a_held_song(void) {
    Synth synth;
    synth_open(&synth, 0);
    MoTechMusicDrain *drain = motech_music_drain_create();
    MoTechMusic music = started();
    CHECK_EQ(motech_music_set_drain(&music, drain), MOTECH_OK);
    MoTechMusicTrack song = live(&synth);
    MoTechMusicTrack high = looped(&g_high_pcm);
    CHECK_EQ(motech_music_play(&music, &high, 0), MOTECH_OK);
    (void)pull(&music, DECLICK);
    CHECK_EQ(motech_music_play(&music, &song, 400), MOTECH_OK);
    (void)pull_send(&music, 100, 1.0f, 100);
    CHECK_EQ(motech_music_hold(&music, true), MOTECH_OK);
    (void)pull_send(&music, DECLICK, 1.0f, DECLICK);
    CHECK(motech_music_uses(&music, &g_high_pcm)); /* a hold alone keeps the fade */
    CHECK(motech_music_drain_next(drain) == nullptr);
    CHECK_EQ(motech_music_stop(&music, 4000), MOTECH_OK);
    CHECK(!motech_music_active(&music));
    CHECK(!motech_music_uses(&music, &g_high_pcm));
    CHECK(motech_music_drain_next(drain) == &synth.source);

    MoTechMusicTrack third = looped(&g_third_pcm);
    CHECK_EQ(motech_music_play(&music, &third, 0), MOTECH_OK);
    CHECK_EQ(pull(&music, 100)[99], 0); /* the hold stays */
    CHECK_EQ(motech_music_hold(&music, false), MOTECH_OK);
    const int32_t *out = pull(&music, DECLICK + 1);
    CHECK(largest_jump(out, DECLICK + 1, 0) <= 2 * 4000 / (int)DECLICK + 1);
    CHECK_EQ(out[DECLICK], 4000);
    motech_music_drain_destroy(drain);
}

/* A stop and a hold in either order end the song once the hold is silent, without a jump. */
static void stop_ends_during_the_ramp(bool hold_first) {
    MoTechMusic music = started();
    MoTechMusicTrack high = looped(&g_high_pcm);
    CHECK_EQ(motech_music_play(&music, &high, 0), MOTECH_OK);
    (void)pull(&music, DECLICK);
    if (hold_first) {
        CHECK_EQ(motech_music_hold(&music, true), MOTECH_OK);
        (void)pull(&music, 1);
        CHECK_EQ(motech_music_stop(&music, 4000), MOTECH_OK);
    } else {
        CHECK_EQ(motech_music_stop(&music, 4000), MOTECH_OK);
        (void)pull(&music, 1);
        CHECK_EQ(motech_music_hold(&music, true), MOTECH_OK);
    }
    CHECK(motech_music_uses(&music, &g_high_pcm));
    const int32_t *out = pull(&music, DECLICK);
    CHECK(largest_jump(out, DECLICK, 8000) <= 2 * 8000 / (int)DECLICK + 5);
    CHECK_EQ(out[DECLICK - 1], 0);
    CHECK(!motech_music_uses(&music, &g_high_pcm));
    CHECK(!motech_music_active(&music));
}

/* Mixes and checks both sides at two frames. */
static void check_sides(MoTechMusic *music, size_t frames, size_t at, int32_t left, int32_t right) {
    const Mixed *mixed = pull_send(music, frames, 1.0f, (int)frames);
    CHECK_NEAR(mixed->sum[at * 2], left, 2);
    CHECK_NEAR(mixed->sum[at * 2 + 1], right, 2);
}

/* Each side ramps to its own gain, keeps it for the next song and never jumps. */
static void stereo_gain_ramps(void) {
    MoTechMusic music = started();
    MoTechMusicTrack high = looped(&g_high_pcm);
    CHECK_EQ(motech_music_play(&music, &high, 0), MOTECH_OK);
    (void)pull(&music, DECLICK);
    CHECK_EQ(motech_music_set_gain(&music, 0.5f, 0.25f, 100), MOTECH_OK);
    check_sides(&music, 50, 49, 6000, 5000);
    check_sides(&music, 51, 50, 4000, 2000);
    CHECK_EQ(motech_music_set_gain(&music, 0.0f, 1.0f, 0), MOTECH_OK); /* the shortest ramp */
    check_sides(&music, DECLICK / 2, DECLICK / 2 - 1, 2000, 5000);
    check_sides(&music, DECLICK, DECLICK - 1, 0, 8000);

    CHECK_EQ(motech_music_stop(&music, 0), MOTECH_OK);
    (void)pull_send(&music, 80, 1.0f, 80);
    CHECK_EQ(motech_music_set_gain(&music, 1.0f, 0.5f, 100000), MOTECH_OK); /* silent: at once */
    MoTechMusicTrack third = looped(&g_third_pcm);
    CHECK_EQ(motech_music_play(&music, &third, 0), MOTECH_OK);
    check_sides(&music, DECLICK + 1, DECLICK, 4000, 2000);

    /* the effect send gets the mean of both sides */
    Synth synth;
    synth_open(&synth, 0);
    MoTechMusic other = started();
    MoTechMusicTrack track = live(&synth);
    CHECK_EQ(motech_music_set_gain(&other, 1.0f, 0.0f, 0), MOTECH_OK);
    CHECK_EQ(motech_music_play(&other, &track, 0), MOTECH_OK);
    const Mixed *mixed = pull_send(&other, DECLICK + 1, 1.0f, DECLICK + 1);
    int32_t want[3];
    voice_frame(voice_place(0, DECLICK), voice_place(1, DECLICK), want);
    CHECK_EQ(mixed->sum[(size_t)DECLICK * 2], want[0]);
    CHECK_EQ(mixed->sum[(size_t)DECLICK * 2 + 1], 0);
    CHECK_EQ(mixed->send[DECLICK], want[2] / 2);

    CHECK_EQ(motech_music_set_gain(nullptr, 1.0f, 1.0f, 0), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_music_set_gain(&(MoTechMusic){0}, 1.0f, 1.0f, 0), MOTECH_ERR_INVALID);
    const float bad[] = {NAN, -0.1f, 1.1f, INFINITY};
    for (size_t i = 0; i < 4; i++) {
        CHECK_EQ(motech_music_set_gain(&music, bad[i], 1.0f, 0), MOTECH_ERR_INVALID);
        CHECK_EQ(motech_music_set_gain(&music, 1.0f, bad[i], 0), MOTECH_ERR_INVALID);
    }
    check_sides(&music, 50, 49, 4000, 2000);
}

/* A song that no one touches is mixed in runs. Each frame still has the value of its sample under
 * the gains, and a change in the middle of a block is heard from its very frame, however the pulls
 * are cut. */
enum { RUN_FRAMES = 3000, RUN_CHANGE = 1501 };

static int32_t run_sample(uint64_t frame, size_t channel) {
    return (int32_t)((frame * (7919u + 104729u * channel)) % 60001u) - 30000;
}

static int run_render(void *self, const MoTechMusicBlock *block) {
    (void)self;
    for (size_t f = 0; f < block->frames; f++) {
        block->stereo[f * 2] = run_sample(block->frame + f, 0);
        block->stereo[f * 2 + 1] = run_sample(block->frame + f, 1);
        block->send[f] = run_sample(block->frame + f, 2);
    }
    return (int)block->frames;
}

static void runs_match(size_t cut) {
    static int32_t sum[RUN_FRAMES * 2], send[RUN_FRAMES], one[RUN_FRAMES * 2], one_send[RUN_FRAMES];
    const MoTechMusicSource source = {.table = MOTECH_TABLE_HEADER(MoTechMusicSource),
                                      .render = run_render};
    const MoTechMusicTrack track = {.source = &source};
    MoTechMusic cuts = started(), frames = started();
    memset(sum, 0, sizeof sum), memset(send, 0, sizeof send);
    memset(one, 0, sizeof one), memset(one_send, 0, sizeof one_send);
    MoTechMusic *both[2] = {&cuts, &frames};
    for (size_t i = 0; i < 2; i++) {
        CHECK(motech_music_set_gain(both[i], 0.75f, 0.3f, 0) == MOTECH_OK);
        CHECK(motech_music_play(both[i], &track, 0) == MOTECH_OK);
    }
    for (size_t at = 0; at < RUN_FRAMES;) {
        size_t stop = at < RUN_CHANGE ? RUN_CHANGE : RUN_FRAMES;
        size_t n = stop - at < cut ? stop - at : cut;
        if (at == RUN_CHANGE) {
            for (size_t i = 0; i < 2; i++) {
                CHECK(motech_music_hold(both[i], true) == MOTECH_OK);
            }
        }
        CHECK(motech_music_mix_send(&cuts, sum + at * 2, send + at, n, 0.5f) == (int)n);
        for (size_t f = at; f < at + n; f++) {
            CHECK(motech_music_mix_send(&frames, one + f * 2, one_send + f, 1, 0.5f) == 1);
        }
        at += n;
    }
    CHECK(memcmp(sum, one, sizeof sum) == 0 && memcmp(send, one_send, sizeof send) == 0);
    const int64_t full = (int64_t)1 << 30;
    const int64_t left = (int64_t)(0.75f * (float)full), right = (int64_t)(0.3f * (float)full);
    for (size_t f = 1000; f < RUN_CHANGE; f++) {
        CHECK(sum[f * 2] == run_sample(f, 0) * left / full / 2);
        CHECK(sum[f * 2 + 1] == run_sample(f, 1) * right / full / 2);
        CHECK(send[f] == run_sample(f, 2) * ((left + right) / 2) / full / 2);
    }
    CHECK(sum[(RUN_FRAMES - 1) * 2] == 0 && send[RUN_FRAMES - 1] == 0);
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
    after_waits_for_silence();
    after_drops_what_waits();
    static const size_t CUTS[] = {1, 7, 63, 64, 65, 200};
    for (size_t i = 0; i < sizeof CUTS / sizeof CUTS[0]; i++) {
        live_loops_wrap(CUTS[i], 1.0f, 1);
    }
    live_loops_wrap(BLOCK, 0.5f, 2);
    send_is_optional();
    live_song_ends(100);
    live_song_ends((size_t)MOTECH_MUSIC_RENDER_FRAMES * 2);
    live_hold_asks_for_nothing();
    live_failure(MOTECH_ERR_IO, false, MOTECH_ERR_IO);
    live_failure((int)MOTECH_MUSIC_RENDER_FRAMES + 1, false, MOTECH_ERR_CONTRACT);
    live_failure((int)MOTECH_MUSIC_RENDER_FRAMES, true, MOTECH_ERR_CONTRACT);
    after_waits_for_a_source();
    fade_to_a_level();
    fade_while_waiting();
    drain_returns_sources();
    drain_refuses_when_full();
    mixer_plays_live();
    mixer_has_one_driver();
    live_refusals();
    start_frame_restores();
    live_start_frame();
    stop_ends_a_held_song();
    stop_ends_during_the_ramp(true);
    stop_ends_during_the_ramp(false);
    stereo_gain_ramps();
    for (size_t i = 0; i < sizeof CUTS / sizeof CUTS[0]; i++) {
        runs_match(CUTS[i]);
    }
    return test_finish();
}
