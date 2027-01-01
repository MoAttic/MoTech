#include <float.h>
#include <limits.h>
#include <stdint.h>

#include "check.h"
#include "motech/audio.h"
#include "motech/audio_spatial.h"

/* Rates from absurdly low to absurdly high. Every expected value is derived from the rate. */
static const uint32_t RATES[] = {1, 37, 984, 7919, 12007, 44100, 48000, 191999, 3000017};
constexpr size_t RATE_COUNT = sizeof(RATES) / sizeof(RATES[0]);
constexpr double TURN = 6.283185307179586;
constexpr double FAR_EAR_SECONDS = 1.0 / 3000.0;
constexpr double FAR_EAR_HZ = 3291.0;
constexpr size_t LONG_FRAMES = 1200;

static const MoTechSpatialListener AT_ORIGIN = {{0, 0, 0}, {0, 0, -1}, {0, 1, 0}};

/* Places a point sound without a fade for one listener that looks along -Z. */
static MoTechSpatialPlacement place_at(float x, float y, float z) {
    MoTechSpatialScene scene = {&AT_ORIGIN, 1, nullptr};
    MoTechSpatialEmitter e = {.position = {x, y, z}, .gain = 1.0f};
    MoTechSpatialPlacement p = {0};
    CHECK_EQ(motech_spatial_place(&scene, &e, &p), MOTECH_OK);
    return p;
}

static void test_directions(void) {
    MoTechSpatialPlacement p = place_at(0, 0, -5);
    CHECK_NEAR(p.distance, 5.0, 1e-6);
    CHECK_NEAR(p.azimuth, 0.0, 1e-6);
    CHECK(p.left == p.right);
    CHECK(p.pan == 0.0f);
    CHECK_NEAR(p.gain, sqrt(0.5), 1e-6);
    CHECK(isinf(p.cutoff_hz));
    p = place_at(3, 0, 0);
    CHECK_NEAR(p.azimuth, TURN / 4, 1e-6);
    CHECK(p.left == 0.0f);
    CHECK_NEAR(p.right, 1.0, 1e-6);
    CHECK(p.pan == 1.0f);
    p = place_at(-3, 0, 0);
    CHECK_NEAR(p.azimuth, -TURN / 4, 1e-6);
    CHECK(p.right == 0.0f);
    CHECK(p.pan == -1.0f);
    p = place_at(0, 0, 9);
    CHECK_NEAR(fabsf(p.azimuth), TURN / 2, 1e-6);
    CHECK_NEAR(p.pan, 0.0, 1e-6);
    p = place_at(0, 4, 0);
    CHECK_NEAR(p.elevation, TURN / 4, 1e-6);
    CHECK_NEAR(p.pan, 0.0, 1e-6);
    p = place_at(0, 0, 0);
    CHECK(p.distance == 0.0f && p.left == p.right);

    /* The power stays 1 all the way round, and gain with pan gives the mixer the same split. */
    for (int i = 0; i < 64; i++) {
        double angle = TURN * i / 64.0;
        p = place_at((float)sin(angle), 0.25f, (float)-cos(angle));
        CHECK_NEAR(p.left * p.left + p.right * p.right, 1.0, 1e-5);
        CHECK_NEAR(p.gain * (p.pan > 0.0f ? 1.0f - p.pan : 1.0f), p.left, 1e-5);
        CHECK_NEAR(p.gain * (p.pan < 0.0f ? 1.0f + p.pan : 1.0f), p.right, 1e-5);
    }
}

/* The placement goes into the voices of the software mixer as it is. */
static void test_plays_on_the_mixer(void) {
    MoTechSoftMixer *mixer = motech_soft_mixer_create(8000, nullptr, MOTECH_AUDIO_CEILING);
    const MoTechAudioApi *api = motech_soft_mixer_api(mixer);
    CHECK(api != nullptr);
    if (api == nullptr) {
        return;
    }
    int16_t tone[] = {10000};
    MoTechPcm pcm = {tone, 1, 1, 984};
    MoTechSpatialPlacement p = place_at(1, 0, -2);
    MoTechPlayDesc desc = {
        .pcm = &pcm, .audio_class = MOTECH_AUDIO_SFX, .gain = p.gain, .pan = p.pan, .loop = true};
    CHECK(api->play_pcm(api->self, &desc) > 0);
    int16_t out[2] = {0};
    CHECK_EQ(api->mix_frames(api->self, out, 1), 1);
    CHECK_NEAR(out[0], p.left * 10000.0f, 6.0);
    CHECK_NEAR(out[1], p.right * 10000.0f, 6.0);
    CHECK(out[1] > out[0]);
    motech_soft_mixer_destroy(mixer);
}

static void test_radius_narrows(void) {
    MoTechSpatialScene scene = {&AT_ORIGIN, 1, nullptr};
    MoTechSpatialEmitter e = {.position = {0.001f, 0, 0}, .radius = 2.0f, .gain = 1.0f};
    MoTechSpatialPlacement p = {0};
    CHECK_EQ(motech_spatial_place(&scene, &e, &p), MOTECH_OK);
    CHECK_NEAR(p.pan, 0.0, 2e-3);
    CHECK_NEAR(p.azimuth, TURN / 4, 1e-6);
    e.position.x = 2.0f;
    CHECK_EQ(motech_spatial_place(&scene, &e, &p), MOTECH_OK);
    CHECK(p.pan == 1.0f);
}

static float fade(uint32_t curve, float distance, float power, float at) {
    MoTechSpatialScene scene = {&AT_ORIGIN, 1, nullptr};
    MoTechSpatialEmitter e = {.position = {0, 0, -at},
                              .gain = 0.5f,
                              .curve = curve,
                              .distance = distance,
                              .power = power};
    MoTechSpatialPlacement p = {0};
    CHECK_EQ(motech_spatial_place(&scene, &e, &p), MOTECH_OK);
    return p.attenuation;
}

/* The fade of a game that never lets a sound under 1024 of 8191, at its source and on the way. */
static void test_linear_fade(void) {
    MoTechSpatialScene scene = {&AT_ORIGIN, 1, nullptr};
    MoTechSpatialEmitter e = {.gain = 0.5f,
                              .curve = MOTECH_SPATIAL_CURVE_LINEAR,
                              .distance = 40.0f,
                              .floor = 1024.0f / 8191.0f};
    const double low = 1024.0 / 8191.0;
    const float at[] = {0.0f, 10.0f, 20.0f, 30.0f, 40.0f, 1e30f};
    const double way[] = {1.0, 0.75, 0.5, 0.25, 0.0, 0.0};
    MoTechSpatialPlacement p = {0};
    for (size_t i = 0; i < 6; i++) {
        e.position.z = -at[i];
        CHECK_EQ(motech_spatial_place(&scene, &e, &p), MOTECH_OK);
        CHECK_NEAR(p.attenuation, 0.5 * (low + (1.0 - low) * way[i]), 1e-6);
    }
    e.floor = 0.0f;
    CHECK_EQ(motech_spatial_place(&scene, &e, &p), MOTECH_OK);
    CHECK(p.attenuation == 0.0f);
    e.floor = 1.0f;
    CHECK_EQ(motech_spatial_place(&scene, &e, &p), MOTECH_OK);
    CHECK(p.attenuation == 0.5f);
}

/* The scene of the seats that listen now. */
static MoTechSpatialScene seat_scene(const MoTechSpatialSeats *seats) {
    return (MoTechSpatialScene){motech_spatial_seats_listeners(seats),
                                motech_spatial_seats_count(seats), nullptr};
}

/* Four seats play, then a match with one: the places of the other three are gone. */
static void test_seats(void) {
    MoTechSpatialSeats *seats = nullptr;
    CHECK_EQ(motech_spatial_seats_create(4, &seats), MOTECH_OK);
    const uint32_t order[] = {2, 0, 3, 1};
    for (size_t i = 0; i < 4; i++) {
        MoTechSpatialListener ear = AT_ORIGIN;
        ear.position.x = (float)order[i] * 100.0f;
        CHECK_EQ(motech_spatial_seat_set(seats, order[i], &ear), MOTECH_OK);
    }
    CHECK_EQ(motech_spatial_seats_count(seats), 4u);
    for (uint32_t i = 0; i < 4; i++) {
        CHECK_EQ(motech_spatial_seats_indices(seats)[i], i);
        CHECK(motech_spatial_seats_listeners(seats)[i].position.x == (float)i * 100.0f);
    }
    MoTechSpatialEmitter e = {.position = {301, 0, 0},
                              .gain = 1.0f,
                              .curve = MOTECH_SPATIAL_CURVE_RANGE,
                              .distance = 50.0f,
                              .power = 1.0f};
    MoTechSpatialPlacement p = {0};
    MoTechSpatialScene scene = seat_scene(seats);
    CHECK_EQ(motech_spatial_place(&scene, &e, &p), MOTECH_OK);
    CHECK_EQ(motech_spatial_seats_indices(seats)[p.listener], 3u);
    CHECK(p.gain > 0.9f);

    motech_spatial_seats_clear(seats);
    CHECK_EQ(motech_spatial_seats_count(seats), 0u);
    scene = seat_scene(seats);
    CHECK_EQ(motech_spatial_place(&scene, &e, &p), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_spatial_seat_set(seats, 1, &AT_ORIGIN), MOTECH_OK);
    scene = seat_scene(seats);
    CHECK_EQ(scene.count, 1u);
    CHECK_EQ(motech_spatial_place(&scene, &e, &p), MOTECH_OK);
    CHECK_EQ(motech_spatial_seats_indices(seats)[p.listener], 1u);
    CHECK(p.gain == 0.0f);

    /* a seat moves in place, and a refused listener leaves the old one */
    MoTechSpatialListener moved = AT_ORIGIN;
    moved.position.y = 7.0f;
    CHECK_EQ(motech_spatial_seat_set(seats, 1, &moved), MOTECH_OK);
    moved.forward = moved.up;
    CHECK_EQ(motech_spatial_seat_set(seats, 1, &moved), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_spatial_seat_set(seats, 0, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_spatial_seats_count(seats), 1u);
    CHECK(motech_spatial_seats_listeners(seats)[0].position.y == 7.0f);
    motech_spatial_seats_destroy(seats);
}

/* A set takes every seat below its capacity, the last one first, and refuses the next one. */
static void fill_seats(uint32_t capacity) {
    MoTechSpatialSeats *seats = nullptr;
    CHECK_EQ(motech_spatial_seats_create(capacity, &seats), MOTECH_OK);
    for (uint32_t seat = capacity; seat > 0; seat--) {
        MoTechSpatialListener ear = AT_ORIGIN;
        ear.position.x = (float)(seat - 1u) * 100.0f;
        CHECK_EQ(motech_spatial_seat_set(seats, seat - 1u, &ear), MOTECH_OK);
    }
    CHECK_EQ(motech_spatial_seat_set(seats, capacity, &AT_ORIGIN), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_spatial_seat_set(seats, UINT32_MAX, &AT_ORIGIN), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_spatial_seats_count(seats), capacity);
    for (uint32_t i = 0; i < capacity; i++) {
        CHECK_EQ(motech_spatial_seats_indices(seats)[i], i);
        CHECK(motech_spatial_seats_listeners(seats)[i].position.x == (float)i * 100.0f);
    }
    MoTechSpatialEmitter e = {.position = {(float)(capacity - 1u) * 100.0f, 0, 0}, .gain = 1.0f};
    MoTechSpatialPlacement p = {0};
    MoTechSpatialScene scene = seat_scene(seats);
    CHECK_EQ(motech_spatial_place(&scene, &e, &p), MOTECH_OK);
    CHECK_EQ(p.listener, capacity - 1u);
    motech_spatial_seats_destroy(seats);
}

static void test_seat_capacities(void) {
    const uint32_t capacities[] = {1, 16, 32, 33, 64, 1000};
    for (size_t i = 0; i < sizeof(capacities) / sizeof(capacities[0]); i++) {
        fill_seats(capacities[i]);
    }
}

static void refuse_capacity(size_t capacity, int status) {
    MoTechSpatialSeats *kept = nullptr;
    CHECK_EQ(motech_spatial_seats_create(1, &kept), MOTECH_OK);
    MoTechSpatialSeats *out = kept;
    CHECK_EQ(motech_spatial_seats_create(capacity, &out), status);
    CHECK(out == nullptr);
    motech_spatial_seats_destroy(kept);
}

static void test_seat_set_refusals(void) {
    CHECK_EQ(motech_spatial_seats_create(4, nullptr), MOTECH_ERR_INVALID);
    refuse_capacity(0, MOTECH_ERR_INVALID);
    refuse_capacity(SIZE_MAX, MOTECH_ERR_INVALID);
    refuse_capacity(SIZE_MAX / sizeof(MoTechSpatialListener), MOTECH_ERR_INVALID);
#ifndef __EMSCRIPTEN__ /* its allocator aborts on a size like this */
    /* The bytes fit a size_t and no machine has them. */
    refuse_capacity(SIZE_MAX / 64u, MOTECH_ERR_NOMEM);
#endif
    CHECK_EQ(motech_spatial_seat_set(nullptr, 0, &AT_ORIGIN), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_spatial_seats_count(nullptr), 0u);
    CHECK(motech_spatial_seats_listeners(nullptr) == nullptr);
    CHECK(motech_spatial_seats_indices(nullptr) == nullptr);
    motech_spatial_seats_clear(nullptr);
    motech_spatial_seats_destroy(nullptr);
}

static void test_fades(void) {
    CHECK(fade(MOTECH_SPATIAL_CURVE_NONE, 0, 0, 1e30f) == 0.5f);
    CHECK(fade(MOTECH_SPATIAL_CURVE_RANGE, 3072, 8, 0) == 0.5f);
    CHECK(fade(MOTECH_SPATIAL_CURVE_RANGE, 3072, 8, 3072) == 0.0f);
    CHECK(fade(MOTECH_SPATIAL_CURVE_RANGE, 3072, 8, 1e30f) == 0.0f);
    for (int i = 1; i < 8; i++) {
        double near = 1.0 - (i / 8.0) * (i / 8.0);
        float at = 3072.0f * (float)i / 8.0f;
        CHECK_NEAR(fade(MOTECH_SPATIAL_CURVE_RANGE, 3072, 8, at), 0.5 * pow(near, 8), 1e-6);
        CHECK_NEAR(fade(MOTECH_SPATIAL_CURVE_RANGE, 3072, 1, at), 0.5 * near, 1e-6);
    }
    CHECK(fade(MOTECH_SPATIAL_CURVE_INVERSE, 10, 1, 7) == 0.5f);
    CHECK_NEAR(fade(MOTECH_SPATIAL_CURVE_INVERSE, 10, 1, 20), 0.25, 1e-6);
    CHECK_NEAR(fade(MOTECH_SPATIAL_CURVE_INVERSE, 10, 1, 40), 0.125, 1e-6);
    CHECK_NEAR(fade(MOTECH_SPATIAL_CURVE_INVERSE, 10, 3, 20), 0.125, 1e-6);
}

static void test_nearest_listener(void) {
    /* The second one looks the other way, so the same sound is on its other side. */
    const MoTechSpatialListener seats[] = {{{0, 0, 0}, {0, 0, -2}, {0, 3, 0}},
                                           {{10, 0, 0}, {0, 0, 7}, {0, 1, 0}}};
    MoTechSpatialScene scene = {seats, 2, nullptr};
    MoTechSpatialEmitter e = {.position = {4, 0, 0}, .gain = 1.0f};
    MoTechSpatialPlacement p = {0};
    CHECK_EQ(motech_spatial_place(&scene, &e, &p), MOTECH_OK);
    CHECK_EQ(p.listener, 0u);
    CHECK_NEAR(p.pan, 1.0, 1e-6);
    e.position.x = 6;
    CHECK_EQ(motech_spatial_place(&scene, &e, &p), MOTECH_OK);
    CHECK_EQ(p.listener, 1u);
    CHECK_NEAR(p.distance, 4.0, 1e-6);
    CHECK_NEAR(p.pan, 1.0, 1e-6);
    e.position.x = 12;
    CHECK_EQ(motech_spatial_place(&scene, &e, &p), MOTECH_OK);
    CHECK_NEAR(p.pan, -1.0, 1e-6);
}

static void refuse(const MoTechSpatialScene *scene, const MoTechSpatialEmitter *e, int status) {
    MoTechSpatialPlacement p = {.listener = 77, .gain = 0.125f};
    CHECK_EQ(motech_spatial_place(scene, e, &p), status);
    CHECK(p.listener == 77 && p.gain == 0.125f);
}

static void test_place_refusals(void) {
    MoTechSpatialScene scene = {&AT_ORIGIN, 1, nullptr};
    const MoTechSpatialEmitter good = {.position = {1, 2, 3}, .gain = 1.0f};
    CHECK_EQ(motech_spatial_place(&scene, &good, nullptr), MOTECH_ERR_INVALID);
    refuse(nullptr, &good, MOTECH_ERR_INVALID);
    refuse(&scene, nullptr, MOTECH_ERR_INVALID);
    refuse(&(MoTechSpatialScene){nullptr, 1, nullptr}, &good, MOTECH_ERR_INVALID);
    refuse(&(MoTechSpatialScene){&AT_ORIGIN, 0, nullptr}, &good, MOTECH_ERR_INVALID);
    MoTechSpatialEmitter bad[11];
    for (size_t i = 0; i < 11; i++) {
        bad[i] = good;
    }
    bad[0].position.y = NAN;
    bad[1].radius = -1.0f;
    bad[2].gain = INFINITY;
    bad[3].gain = -0.5f;
    bad[4].curve = MOTECH_SPATIAL_CURVE_COUNT;
    bad[5].curve = MOTECH_SPATIAL_CURVE_RANGE; /* no distance */
    bad[6].curve = MOTECH_SPATIAL_CURVE_INVERSE;
    bad[6].distance = 4.0f; /* no power */
    bad[7].curve = MOTECH_SPATIAL_CURVE_RANGE;
    bad[7].distance = NAN;
    bad[7].power = 1.0f;
    for (size_t i = 8; i < 11; i++) {
        bad[i].curve = MOTECH_SPATIAL_CURVE_LINEAR;
        bad[i].distance = 4.0f;
    }
    bad[8].floor = 1.5f;
    bad[9].floor = NAN;
    bad[10].distance = 0.0f;
    for (size_t i = 0; i < 11; i++) {
        refuse(&scene, &bad[i], MOTECH_ERR_INVALID);
    }
    const MoTechSpatialListener lost[] = {{{0, 0, 0}, {0, 0, 0}, {0, 1, 0}},
                                          {{0, 0, 0}, {0, 2, 0}, {0, 1, 0}},
                                          {{0, 0, 0}, {0, 0, 1}, {0, NAN, 0}},
                                          {{INFINITY, 0, 0}, {0, 0, 1}, {0, 1, 0}}};
    for (size_t i = 0; i < 4; i++) {
        refuse(&(MoTechSpatialScene){&lost[i], 1, nullptr}, &good, MOTECH_ERR_INVALID);
    }
}

/* A wall of a test: what it answers and how often it was asked. */
typedef struct Wall {
    MoTechSpatialOcclusion answer;
    int status;
    int asked;
    bool forgets;
} Wall;

static int wall_occlude(void *self, MoTechVec3 ear, MoTechVec3 source,
                        MoTechSpatialOcclusion *out) {
    Wall *wall = (Wall *)self;
    CHECK(ear.x == 0.0f && source.z == -5.0f);
    wall->asked++;
    out->gain = wall->answer.gain;
    if (!wall->forgets) {
        out->cutoff_hz = wall->answer.cutoff_hz;
    }
    return wall->status;
}

static void test_occlusion(void) {
    Wall wall = {.answer = {0.25f, 800.0f}};
    MoTechSpatialHooks hooks = {
        .table = MOTECH_TABLE_HEADER(MoTechSpatialHooks), .self = &wall, .occlude = wall_occlude};
    MoTechSpatialScene scene = {&AT_ORIGIN, 1, &hooks};
    MoTechSpatialEmitter e = {.position = {0, 0, -5},
                              .gain = 1.0f,
                              .curve = MOTECH_SPATIAL_CURVE_RANGE,
                              .distance = 10.0f,
                              .power = 1.0f};
    MoTechSpatialPlacement p = {0};
    CHECK_EQ(motech_spatial_place(&scene, &e, &p), MOTECH_OK);
    CHECK_NEAR(p.attenuation, 0.75 * 0.25, 1e-6);
    CHECK_NEAR(p.gain, 0.75 * 0.25 * sqrt(0.5), 1e-6);
    CHECK(p.cutoff_hz == 800.0f);
    CHECK_EQ(wall.asked, 1);
    wall.answer = (MoTechSpatialOcclusion){1.0f, INFINITY};
    CHECK_EQ(motech_spatial_place(&scene, &e, &p), MOTECH_OK);

    wall.answer.gain = 1.5f;
    refuse(&scene, &e, MOTECH_ERR_CONTRACT);
    wall.answer = (MoTechSpatialOcclusion){1.0f, 0.0f};
    refuse(&scene, &e, MOTECH_ERR_CONTRACT);
    wall.forgets = true;
    refuse(&scene, &e, MOTECH_ERR_CONTRACT);
    wall.status = MOTECH_ERR_IO;
    refuse(&scene, &e, MOTECH_ERR_IO);

    /* A sound out of range costs no ray cast. */
    int asked = wall.asked;
    e.distance = 5.0f;
    CHECK_EQ(motech_spatial_place(&scene, &e, &p), MOTECH_OK);
    CHECK(p.gain == 0.0f);
    CHECK_EQ(wall.asked, asked);

    /* A table without a prefix or too short is refused by both users of the hooks. */
    hooks.table = (MoTechTableHeader){0};
    refuse(&scene, &e, MOTECH_ERR_VERSION);
    hooks.table = (MoTechTableHeader){sizeof(MoTechTableHeader), MOTECH_ABI_VERSION};
    refuse(&scene, &e, MOTECH_ERR_CONTRACT);
    MoTechSpatialVoice voice = {0};
    const MoTechSpatialBlock empty = {.sample_rate = 37, .layout = MOTECH_SPEAKERS_STEREO};
    CHECK_EQ(motech_spatial_voice_render(&voice, &p, &empty, &hooks), MOTECH_ERR_CONTRACT);
    CHECK(!voice.started);
}

static int render(MoTechSpatialVoice *voice, const MoTechSpatialPlacement *p, const float *mono,
                  float *bus, size_t frames, uint32_t rate) {
    MoTechSpatialBlock block = {mono, bus, frames, rate, MOTECH_SPEAKERS_STEREO};
    return motech_spatial_voice_render(voice, p, &block, nullptr);
}

/* A fresh voice plays its placement from the first frame and adds to what the bus holds. */
static void test_voice_split(void) {
    const float mono[] = {1.0f, -0.5f, 0.25f};
    MoTechSpatialPlacement p = place_at(1, 0, -1);
    for (size_t r = 0; r < RATE_COUNT; r++) {
        float bus[6] = {0.125f, 0.125f};
        MoTechSpatialVoice voice = {0};
        CHECK_EQ(render(&voice, &p, mono, bus, 3, RATES[r]), 3);
        CHECK_NEAR(bus[0], 0.125f + p.left, 1e-6);
        CHECK_NEAR(bus[1], 0.125f + p.right, 1e-6);
        CHECK_NEAR(bus[4], 0.25f * p.left, 1e-6);
        CHECK_NEAR(bus[5], 0.25f * p.right, 1e-6);
    }
}

/* A glide and a low pass take the same time in seconds at every rate. */
static void test_voice_times(void) {
    float mono[LONG_FRAMES];
    float bus[LONG_FRAMES * 2];
    for (size_t i = 0; i < LONG_FRAMES; i++) {
        mono[i] = 1.0f;
    }
    for (size_t r = 0; r < RATE_COUNT; r++) {
        double rate = RATES[r];
        MoTechSpatialPlacement p = place_at(-1, 0, 0);
        MoTechSpatialVoice voice = {0};
        CHECK_EQ(render(&voice, &p, mono, bus, 0, RATES[r]), 0);
        p.attenuation = 0.0f;
        memset(bus, 0, sizeof bus);
        CHECK_EQ(render(&voice, &p, mono, bus, LONG_FRAMES, RATES[r]), (int)LONG_FRAMES);
        for (size_t i = 0; i < LONG_FRAMES; i += 97) {
            CHECK_NEAR(bus[i * 2], exp(-750.0 * (double)(i + 1) / rate), 1e-4);
            CHECK(bus[i * 2 + 1] == 0.0f);
        }
        p.attenuation = 1.0f;
        p.cutoff_hz = 20.0f;
        voice = (MoTechSpatialVoice){0};
        memset(bus, 0, sizeof bus);
        CHECK_EQ(render(&voice, &p, mono, bus, LONG_FRAMES, RATES[r]), (int)LONG_FRAMES);
        for (size_t i = 0; i < LONG_FRAMES; i += 97) {
            CHECK_NEAR(bus[i * 2], 1.0 - exp(-TURN * 20.0 * (double)(i + 1) / rate), 1e-4);
        }
    }
}

static void test_voice_blocks(void) {
    float mono[LONG_FRAMES];
    float whole[LONG_FRAMES * 2] = {0};
    float cut[LONG_FRAMES * 2] = {0};
    for (size_t i = 0; i < LONG_FRAMES; i++) {
        mono[i] = (float)((i * 7919u) % 997u) / 997.0f - 0.5f;
    }
    MoTechSpatialPlacement from = place_at(-1, 0, -1);
    MoTechSpatialPlacement to = place_at(5, 0, 1);
    to.cutoff_hz = 300.0f;
    MoTechSpatialVoice a = {0};
    MoTechSpatialVoice b = {0};
    CHECK_EQ(render(&a, &from, mono, whole, 1, 984), 1);
    CHECK_EQ(render(&b, &from, mono, cut, 1, 984), 1);
    CHECK_EQ(render(&a, &to, mono + 1, whole + 2, LONG_FRAMES - 1, 984), (int)LONG_FRAMES - 1);
    for (size_t at = 1, step = 1; at < LONG_FRAMES; at += step, step = step % 41 + 3) {
        step = step < LONG_FRAMES - at ? step : LONG_FRAMES - at;
        CHECK_EQ(render(&b, &to, mono + at, cut + at * 2, step, 984), (int)step);
    }
    size_t differ = 0;
    for (size_t i = 0; i < LONG_FRAMES * 2; i++) {
        differ += whole[i] != cut[i] ? 1u : 0u;
    }
    CHECK_EQ(differ, 0u);
}

static void test_voice_refusals(void) {
    float mono[2] = {1.0f, NAN};
    float bus[4] = {0};
    MoTechSpatialPlacement p = place_at(0, 0, -1);
    MoTechSpatialVoice voice = {0};
    CHECK_EQ(render(nullptr, &p, mono, bus, 1, 37), MOTECH_ERR_INVALID);
    CHECK_EQ(render(&voice, nullptr, mono, bus, 1, 37), MOTECH_ERR_INVALID);
    CHECK_EQ(render(&voice, &p, nullptr, bus, 1, 37), MOTECH_ERR_INVALID);
    CHECK_EQ(render(&voice, &p, mono, nullptr, 1, 37), MOTECH_ERR_INVALID);
    CHECK_EQ(render(&voice, &p, mono, bus, 1, 0), MOTECH_ERR_INVALID);
    CHECK_EQ(render(&voice, &p, mono, bus, 2, 37), MOTECH_ERR_INVALID);
    CHECK_EQ(render(&voice, &p, mono, bus, (size_t)INT_MAX + 1, 37), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_spatial_voice_render(&voice, &p, nullptr, nullptr), MOTECH_ERR_INVALID);
    const uint32_t layouts[] = {MOTECH_SPEAKERS_AUTO, MOTECH_SPEAKERS_COUNT, UINT32_MAX};
    for (size_t i = 0; i < 3; i++) {
        const MoTechSpatialBlock block = {mono, bus, 1, 37, layouts[i]};
        CHECK_EQ(motech_spatial_voice_render(&voice, &p, &block, nullptr), MOTECH_ERR_INVALID);
    }
    p.focus = 1.5f;
    CHECK_EQ(render(&voice, &p, mono, bus, 1, 37), MOTECH_ERR_INVALID);
    p.focus = 1.0f;
    p.cutoff_hz = 0.0f;
    CHECK_EQ(render(&voice, &p, mono, bus, 1, 37), MOTECH_ERR_INVALID);
    CHECK(!voice.started && bus[0] == 0.0f);

    /* The largest samples stay finite in the filter. */
    const float huge[] = {FLT_MAX, -FLT_MAX, FLT_MAX};
    float loud[6] = {0};
    p.cutoff_hz = 5.0f;
    CHECK_EQ(render(&voice, &p, huge, loud, 3, 37), 3);
    for (size_t i = 0; i < 6; i++) {
        CHECK(isfinite(loud[i]));
    }
}

/* An HRTF of a test: it puts the block on the left bus, scaled, and counts frames in the voice. */
static int fake_hrtf(void *self, MoTechSpatialVoice *voice, const MoTechSpatialPlacement *p,
                     const MoTechSpatialBlock *block) {
    size_t *heard = (size_t *)voice->user;
    CHECK(block->frames > 0 && block->frames <= MOTECH_SPATIAL_HOOK_FRAMES);
    CHECK_EQ(block->sample_rate, 984u);
    CHECK_NEAR(p->azimuth, TURN / 4, 1e-6);
    for (size_t f = 0; f < block->frames; f++) {
        block->bus[f * 2] += block->mono[f] * 2.0f;
    }
    *heard += block->frames;
    return *(const int *)self;
}

static void test_hrtf(void) {
    int status = MOTECH_OK;
    size_t heard = 0;
    MoTechSpatialHooks hooks = {
        .table = MOTECH_TABLE_HEADER(MoTechSpatialHooks), .self = &status, .hrtf = fake_hrtf};
    MoTechSpatialPlacement p = place_at(1, 0, 0);
    p.attenuation = 0.25f;
    float mono[600];
    float bus[1200] = {0};
    for (size_t i = 0; i < 600; i++) {
        mono[i] = 1.0f;
    }
    MoTechSpatialVoice voice = {.user = &heard};
    MoTechSpatialBlock block = {mono, bus, 600, 984, MOTECH_SPEAKERS_HEADPHONES};
    CHECK_EQ(motech_spatial_voice_render(&voice, &p, &block, &hooks), 600);
    CHECK_EQ(heard, 600u);
    CHECK(bus[0] == 0.5f && bus[1] == 0.0f && bus[1198] == 0.5f);
    status = MOTECH_ERR_IO;
    CHECK_EQ(motech_spatial_voice_render(&voice, &p, &block, &hooks), MOTECH_ERR_IO);

    /* speakers around the listener need no HRTF */
    float around[6] = {0};
    MoTechSpatialVoice fresh = {.user = &heard};
    block = (MoTechSpatialBlock){mono, around, 1, 984, MOTECH_SPEAKERS_SURROUND51};
    CHECK_EQ(motech_spatial_voice_render(&fresh, &p, &block, &hooks), 1);
    CHECK_EQ(heard, 600u + 256u);
}

/* Renders one frame of a fresh voice from an angle in degrees, positive to the right. */
static void ring_at(uint32_t layout, double degrees, float radius, float *bus) {
    double angle = degrees / 360.0 * TURN;
    MoTechSpatialScene scene = {&AT_ORIGIN, 1, nullptr};
    MoTechSpatialEmitter e = {
        .position = {(float)sin(angle), 0, (float)-cos(angle)}, .radius = radius, .gain = 1.0f};
    MoTechSpatialPlacement p = {0};
    CHECK_EQ(motech_spatial_place(&scene, &e, &p), MOTECH_OK);
    const float mono[] = {1.0f};
    MoTechSpatialVoice voice = {0};
    memset(bus, 0, sizeof(float) * MOTECH_SPATIAL_MAX_CHANNELS);
    const MoTechSpatialBlock block = {mono, bus, 1, 984, layout};
    CHECK_EQ(motech_spatial_voice_render(&voice, &p, &block, nullptr), 1);
}

/* Compares every channel of a sound from an angle. */
static void check_ring(uint32_t layout, double degrees, const float *expected) {
    float bus[MOTECH_SPATIAL_MAX_CHANNELS];
    ring_at(layout, degrees, 0.0f, bus);
    for (size_t ch = 0; ch < MOTECH_SPATIAL_MAX_CHANNELS; ch++) {
        CHECK_NEAR(bus[ch], expected[ch], 1e-4);
    }
}

/* Channels: front left and right, centre, bass, rear left and right, side left and right. */
static void test_surround_directions(void) {
    const float half = sqrtf(0.5f);
    const float near = cosf((float)TURN * 3.0f / 16.0f); /* three quarters of the way over */
    const float far = sinf((float)TURN * 3.0f / 16.0f);
    check_ring(MOTECH_SPEAKERS_SURROUND51, 0, (const float[8]){0, 0, 1});
    check_ring(MOTECH_SPEAKERS_SURROUND51, 30, (const float[8]){0, 1});
    check_ring(MOTECH_SPEAKERS_SURROUND51, -30, (const float[8]){1});
    check_ring(MOTECH_SPEAKERS_SURROUND51, 90, (const float[8]){0, near, 0, 0, 0, far});
    check_ring(MOTECH_SPEAKERS_SURROUND51, -90, (const float[8]){near, 0, 0, 0, far});
    check_ring(MOTECH_SPEAKERS_SURROUND51, 180, (const float[8]){0, 0, 0, 0, half, half});
    check_ring(MOTECH_SPEAKERS_SURROUND71, 90, (const float[8]){0, 0, 0, 0, 0, 0, 0, 1});
    check_ring(MOTECH_SPEAKERS_SURROUND71, -120, (const float[8]){0, 0, 0, 0, half, 0, half});
    check_ring(MOTECH_SPEAKERS_SURROUND71, 180, (const float[8]){0, 0, 0, 0, half, half});

    /* the power stays 1 all the way round, near the head too, and the bass stays silent */
    const uint32_t layouts[] = {MOTECH_SPEAKERS_SURROUND51, MOTECH_SPEAKERS_SURROUND71};
    const float radii[] = {0.0f, 3.0f, 1e6f};
    float bus[MOTECH_SPATIAL_MAX_CHANNELS];
    for (int i = 0; i < 6 * 72; i++) {
        ring_at(layouts[i % 2], 5.0 * i, radii[i % 3], bus);
        double power = 0.0;
        for (size_t ch = 0; ch < MOTECH_SPATIAL_MAX_CHANNELS; ch++) {
            power += (double)bus[ch] * (double)bus[ch];
        }
        CHECK_NEAR(power, 1.0, 1e-5);
        CHECK(bus[3] == 0.0f);
    }
    /* no angle falls between two speakers, right on one of them or a rounding step beside it */
    const float stands[] = {-2.61799388f, -1.91986218f, -1.57079633f, -0.52359878f, 0.0f,
                            0.52359878f,  1.57079633f,  1.91986218f,  2.61799388f,  3.14159274f};
    const float mono[] = {1.0f};
    for (size_t i = 0; i < 6 * sizeof(stands) / sizeof(stands[0]); i++) {
        const float side[] = {-4.0f, stands[i / 6], 4.0f};
        MoTechSpatialPlacement p = place_at(0, 0, -1);
        p.azimuth = nextafterf(stands[i / 6], side[i % 3]);
        MoTechSpatialVoice voice = {0};
        memset(bus, 0, sizeof bus);
        const MoTechSpatialBlock block = {mono, bus, 1, 984, layouts[i % 2]};
        CHECK_EQ(motech_spatial_voice_render(&voice, &p, &block, nullptr), 1);
        double power = 0.0;
        for (size_t ch = 0; ch < MOTECH_SPATIAL_MAX_CHANNELS; ch++) {
            power += (double)bus[ch] * (double)bus[ch];
        }
        CHECK_NEAR(power, 1.0, 1e-5);
    }
    /* a sound on top of the listener comes from everywhere */
    ring_at(MOTECH_SPEAKERS_SURROUND51, 77, 1e6f, bus);
    CHECK_NEAR(bus[0], sqrt(0.2), 1e-3);
    CHECK_NEAR(bus[4], sqrt(0.2), 1e-3);
}

/*
 * The impulse response of the far ear at any rate: its sum is the far gain and its mean time is the
 * way round the head plus the mean time of the low pass.
 */
static void test_crossfeed_rates(void) {
    for (size_t r = 0; r < RATE_COUNT; r++) {
        double rate = RATES[r];
        MoTechSpatialOutput *stage = nullptr;
        CHECK_EQ(motech_spatial_output_create(MOTECH_SPEAKERS_HEADPHONES, RATES[r], &stage),
                 MOTECH_OK);
        CHECK_EQ(motech_spatial_output_channels(stage), 2u);
        size_t span = (size_t)(rate * 0.002) + 4;
        double sum = 0.0;
        double when = 0.0;
        for (size_t i = 0; i < span; i++) {
            float frame[2] = {i == 0 ? 1.0f : 0.0f, 0.0f};
            CHECK_EQ(motech_spatial_output_apply(stage, frame, frame, 1), 1);
            CHECK_NEAR(frame[0], i == 0 ? 0.78 : 0.0, 1e-6);
            sum += (double)frame[1];
            when += (double)frame[1] * (double)i;
        }
        double keep = exp(-TURN * FAR_EAR_HZ / rate);
        CHECK_NEAR(sum, 0.3, 1e-4);
        double expected = rate * FAR_EAR_SECONDS + keep / (1.0 - keep);
        CHECK_NEAR(when / sum, expected, 1e-3 * (1.0 + expected));
        motech_spatial_output_destroy(stage);
    }
}

/* Shapes one frame at an odd rate and compares every channel. */
static void check_spread(uint32_t layout, const float *expected, size_t channels) {
    MoTechSpatialOutput *stage = nullptr;
    CHECK_EQ(motech_spatial_output_create(layout, 984, &stage), MOTECH_OK);
    CHECK_EQ(motech_spatial_output_channels(stage), channels);
    const float mix[4] = {0, 0, 0.5f, -1.0f};
    float out[2 * MOTECH_SPATIAL_MAX_CHANNELS + 1];
    out[2 * channels] = 9.0f;
    CHECK_EQ(motech_spatial_output_apply(stage, mix, out, 2), 2);
    for (size_t ch = 0; ch < channels; ch++) {
        CHECK(out[ch] == 0.0f);
        CHECK_NEAR(out[channels + ch], expected[ch], 1e-6);
    }
    CHECK(out[2 * channels] == 9.0f);
    motech_spatial_output_destroy(stage);
}

static void test_speakers(void) {
    check_spread(MOTECH_SPEAKERS_STEREO, (const float[]){0.5f, -1.0f}, 2);
    check_spread(MOTECH_SPEAKERS_SURROUND51,
                 (const float[]){0.5f, -1.0f, -0.175f, 0.0f, 0.25f, -0.5f}, 6);
    check_spread(MOTECH_SPEAKERS_SURROUND71,
                 (const float[]){0.5f, -1.0f, -0.175f, 0.0f, 0.175f, -0.35f, 0.25f, -0.5f}, 8);
}

static void test_output_refusals(void) {
    MoTechSpatialOutput *stage = nullptr;
    CHECK_EQ(motech_spatial_output_create(MOTECH_SPEAKERS_STEREO, 984, nullptr),
             MOTECH_ERR_INVALID);
    CHECK_EQ(motech_spatial_output_create(MOTECH_SPEAKERS_STEREO, 0, &stage), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_spatial_output_create(MOTECH_SPEAKERS_AUTO, 984, &stage), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_spatial_output_create(MOTECH_SPEAKERS_COUNT, 984, &stage), MOTECH_ERR_INVALID);
    CHECK(stage == nullptr);
    CHECK_EQ(motech_spatial_output_channels(nullptr), 0u);
    motech_spatial_output_destroy(nullptr);

    CHECK_EQ(motech_spatial_output_create(MOTECH_SPEAKERS_HEADPHONES, 984, &stage), MOTECH_OK);
    float mix[4] = {0.5f, 0.5f, INFINITY, 0.0f};
    float out[4] = {7.0f, 7.0f, 7.0f, 7.0f};
    CHECK_EQ(motech_spatial_output_apply(nullptr, mix, out, 1), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_spatial_output_apply(stage, nullptr, out, 1), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_spatial_output_apply(stage, mix, nullptr, 1), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_spatial_output_apply(stage, mix, out, 2), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_spatial_output_apply(stage, mix, out, (size_t)INT_MAX + 1), MOTECH_ERR_INVALID);
    CHECK(out[0] == 7.0f);
    CHECK_EQ(motech_spatial_output_apply(stage, nullptr, nullptr, 0), 0);

    /* Sound beyond full scale is not cut here, and the largest one stays finite. */
    for (int i = 0; i < 50; i++) {
        const float loud[2] = {2.0f, 2.0f};
        CHECK_EQ(motech_spatial_output_apply(stage, loud, out, 1), 1);
    }
    CHECK_NEAR(out[0], 2.0 * 1.08, 1e-5);
    for (int i = 0; i < 50; i++) {
        const float huge[2] = {FLT_MAX, FLT_MAX};
        CHECK_EQ(motech_spatial_output_apply(stage, huge, out, 1), 1);
        CHECK(isfinite(out[0]) && isfinite(out[1]) && out[0] > 1.0f);
    }
    motech_spatial_output_destroy(stage);
}

int main(void) {
    test_begin();
    test_directions();
    test_plays_on_the_mixer();
    test_radius_narrows();
    test_fades();
    test_linear_fade();
    test_seats();
    test_seat_capacities();
    test_seat_set_refusals();
    test_nearest_listener();
    test_place_refusals();
    test_occlusion();
    test_voice_split();
    test_voice_times();
    test_voice_blocks();
    test_voice_refusals();
    test_hrtf();
    test_surround_directions();
    test_crossfeed_rates();
    test_speakers();
    test_output_refusals();
    return test_finish();
}
