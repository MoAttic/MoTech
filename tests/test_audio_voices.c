/* The release of a stopped voice and the choice of the voice that gives way to a new one. */
#include <limits.h>

#include "check.h"
#include "motech/audio.h"
#include "test_cvars.h"

/* At 8000 Hz the release of a voice that names none is 40 frames. */
enum : uint32_t { RATE = 8000, RELEASE = 40, LEVEL = 8000 };

static int16_t g_loud[] = {LEVEL};
static int16_t g_soft[] = {500};
static const MoTechPcm g_loud_pcm = {g_loud, 1, 1, RATE};
static const MoTechPcm g_soft_pcm = {g_soft, 1, 1, RATE};

static MoTechSoftMixer *g_mixer;
static const MoTechAudioApi *g_api;

static void open_mixer(MoTechCvarRegistry *cvars, float ceiling) {
    motech_soft_mixer_destroy(g_mixer);
    g_mixer = motech_soft_mixer_create(RATE, cvars, ceiling);
    CHECK(g_mixer != nullptr);
    g_api = motech_soft_mixer_api(g_mixer);
}

static MoTechPlayDesc looped(const MoTechPcm *pcm) {
    return (MoTechPlayDesc){
        .pcm = pcm, .audio_class = MOTECH_AUDIO_SFX, .gain = 1.0f, .loop = true};
}

static int play(MoTechPlayDesc desc) {
    return g_api->play_pcm(g_api->self, &desc);
}

static int stop(int voice) {
    return g_api->stop_voice(g_api->self, voice);
}

/* Mixes and returns the interleaved frames. */
static const int16_t *pull(size_t frames) {
    static int16_t out[2 * 1024];
    CHECK_EQ(g_api->mix_frames(g_api->self, out, frames), (int)frames);
    return out;
}

static void test_release_frames(void) {
    CHECK_EQ(motech_audio_release_frames(0, 8000), 40u);
    CHECK_EQ(motech_audio_release_frames(0, 48000), 240u);
    CHECK_EQ(motech_audio_release_frames(0, 44100), 221u); /* 220.5 is rounded up */
    CHECK_EQ(motech_audio_release_frames(MOTECH_AUDIO_RELEASE_US, 44100), 221u);
    CHECK_EQ(motech_audio_release_frames(400000, 22050), 8820u);
    CHECK_EQ(motech_audio_release_frames(1, 8000), 1u);
    CHECK_EQ(motech_audio_release_frames(UINT32_MAX, 192000), 824633721u);
    CHECK_EQ(motech_audio_release_frames(0, 7999), 0u);
    CHECK_EQ(motech_audio_release_frames(0, 192001), 0u);
}

/* A stopped loop falls in a straight line over its release, however the host cuts its pulls. */
static void check_release(uint32_t release_us, size_t frames) {
    open_mixer(nullptr, MOTECH_AUDIO_CEILING);
    MoTechPlayDesc desc = looped(&g_loud_pcm);
    desc.release_us = release_us;
    int voice = play(desc);
    CHECK_EQ(pull(1)[0], (int)LEVEL);
    CHECK_EQ(stop(voice), MOTECH_OK);
    CHECK_EQ(stop(voice), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(g_api->set_gain(g_api->self, voice, 1.0f), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(motech_soft_mixer_active_voices(g_mixer), 0u);
    size_t wrong = 0;
    for (size_t done = 0, step = 1; done < frames + 50; done += step, step = step % 41 + 3) {
        const int16_t *out = pull(step);
        for (size_t i = 0; i < step; i++) {
            size_t at = done + i;
            int64_t left = at < frames ? (int64_t)(frames - 1 - at) : 0;
            wrong += out[i * 2] != LEVEL * left / (int64_t)frames ? 1u : 0u;
            wrong += out[i * 2 + 1] != out[i * 2] ? 1u : 0u;
        }
    }
    CHECK_EQ(wrong, 0u);
}

/* A one shot that ends inside its release ends there. */
static void test_release_of_one_shot(void) {
    static int16_t tone[10];
    for (size_t i = 0; i < 10; i++) {
        tone[i] = LEVEL;
    }
    const MoTechPcm pcm = {tone, 10, 1, RATE};
    open_mixer(nullptr, MOTECH_AUDIO_CEILING);
    MoTechPlayDesc desc = looped(&pcm);
    desc.loop = false;
    int voice = play(desc);
    (void)pull(5);
    CHECK_EQ(stop(voice), MOTECH_OK);
    const int16_t *out = pull(10);
    CHECK_EQ(out[0], (int)(LEVEL * 39 / RELEASE));
    CHECK_EQ(out[(size_t)2 * 4], (int)(LEVEL * 35 / RELEASE));
    CHECK_EQ(out[(size_t)2 * 5], 0);
}

/* A release keeps its place through a hold. A voice stopped while it is held is over at once. */
static void test_release_and_hold(void) {
    open_mixer(nullptr, MOTECH_AUDIO_CEILING);
    int first = play(looped(&g_loud_pcm));
    int second = play(looped(&g_soft_pcm));
    (void)pull(1);
    CHECK_EQ(stop(first), MOTECH_OK);
    (void)pull(10);
    CHECK_EQ(g_api->set_gameplay_hold(g_api->self, true), MOTECH_OK);
    CHECK_EQ(pull(100)[0], 0);
    CHECK_EQ(stop(second), MOTECH_OK);
    CHECK_EQ(g_api->set_gameplay_hold(g_api->self, false), MOTECH_OK);
    const int16_t *out = pull(40);
    CHECK_EQ(out[0], (int)(LEVEL * 29 / RELEASE));
    CHECK_EQ(out[(size_t)2 * 29], 0);
}

static void test_steal_choice(void) {
    const MoTechAudioRank voices[] = {
        {2, 0.1f, 1}, {1, 0.5f, 9}, {1, 0.25f, 7}, {1, 0.25f, 4}, {3, 0.0f, 2}};
    const MoTechAudioRank louder = {1, 0.3f, 0};
    const MoTechAudioRank equal = {1, 0.25f, 0};
    const MoTechAudioRank quieter = {1, 0.2f, 0};
    const MoTechAudioRank higher = {2, 0.0f, 0};
    const MoTechAudioRank lower = {0, 1.0f, 0};
    CHECK_EQ(motech_audio_steal(voices, 5, &louder), 3); /* the older of the two quiet ones */
    CHECK_EQ(motech_audio_steal(voices, 5, &equal), 3);
    CHECK_EQ(motech_audio_steal(voices, 5, &quieter), MOTECH_ERR_FULL);
    CHECK_EQ(motech_audio_steal(voices, 5, &higher), 3);
    CHECK_EQ(motech_audio_steal(voices, 5, &lower), MOTECH_ERR_FULL);
    CHECK_EQ(motech_audio_steal(voices, 1, &louder), MOTECH_ERR_FULL);

    const MoTechAudioRank broken[] = {{0, 0.5f, 1}, {0, NAN, 2}};
    CHECK_EQ(motech_audio_steal(broken, 2, &louder), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_audio_steal(voices, 5, &broken[1]), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_audio_steal(voices, 5, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_audio_steal(nullptr, 5, &louder), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_audio_steal(voices, 0, &louder), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_audio_steal(voices, (size_t)INT_MAX + 1, &louder), MOTECH_ERR_INVALID);
}

/* The mixer gives up the lowest priority first, then the quietest, and never a higher one. */
static void test_mixer_steals(void) {
    open_mixer(nullptr, MOTECH_AUDIO_CEILING);
    int ids[MOTECH_AUDIO_MAX_VOICES];
    MoTechPlayDesc desc = looped(&g_soft_pcm);
    for (size_t i = 0; i < MOTECH_AUDIO_MAX_VOICES; i++) {
        desc.priority = i == 5 ? 0 : 1;
        desc.gain = i == 5 ? 1.0f : (float)(i + 1) / 64.0f;
        ids[i] = play(desc);
        CHECK(ids[i] > 0);
    }
    desc.priority = 0;
    desc.gain = 0.5f; /* as low as voice 5 and quieter */
    CHECK_EQ(play(desc), MOTECH_ERR_FULL);
    desc.gain = 1.0f;
    int low = play(desc);
    CHECK(low > ids[MOTECH_AUDIO_MAX_VOICES - 1]);
    CHECK_EQ(stop(ids[5]), MOTECH_ERR_NOT_FOUND);
    desc.priority = 1;
    desc.gain = 0.75f;
    CHECK(play(desc) > low);
    CHECK_EQ(stop(low), MOTECH_ERR_NOT_FOUND);
    CHECK(play(desc) > 0); /* now voice 0 is the quietest of equals */
    CHECK_EQ(stop(ids[0]), MOTECH_ERR_NOT_FOUND);
    desc.priority = 0;
    desc.gain = 1.0f;
    CHECK_EQ(play(desc), MOTECH_ERR_FULL);
    CHECK_EQ(motech_soft_mixer_active_voices(g_mixer), MOTECH_AUDIO_MAX_VOICES);
    CHECK_EQ(stop(ids[1]), MOTECH_OK);
}

/* The volume of the class counts, so a full song voice under a low music volume goes first. */
static void test_steal_hears_class_volume(void) {
    MoTechCvarRegistry *cvars = motech_cvar_registry_create();
    open_mixer(cvars, MOTECH_AUDIO_CEILING);
    CHECK_EQ(motech_cvar_set(cvars, MOTECH_CVAR_S_MUSICVOLUME, "0.25"), MOTECH_OK);
    MoTechPlayDesc desc = looped(&g_soft_pcm);
    desc.gain = 0.5f;
    for (size_t i = 1; i < MOTECH_AUDIO_MAX_VOICES; i++) {
        CHECK(play(desc) > 0);
    }
    desc.audio_class = MOTECH_AUDIO_MUSIC;
    desc.gain = 1.0f;
    int song = play(desc);
    CHECK(song > 0);
    desc.audio_class = MOTECH_AUDIO_UI;
    desc.gain = 0.5f;
    CHECK(play(desc) > song);
    CHECK_EQ(stop(song), MOTECH_ERR_NOT_FOUND);
    motech_soft_mixer_destroy(g_mixer);
    g_mixer = nullptr;
    motech_cvar_registry_destroy(cvars);
}

/*
 * More steals in one moment than releases fit. The voice that is cut was heard at 500, so it ramps
 * down like the 32 others and no frame drops.
 */
static void test_steals_beyond_the_tails(void) {
    open_mixer(nullptr, 1.0f); /* the ramp reaches 32500 */
    constexpr int VOICES = (int)MOTECH_AUDIO_MAX_VOICES;
    for (int i = 0; i < VOICES; i++) {
        CHECK(play(looped(&g_soft_pcm)) > 0);
    }
    CHECK_EQ(pull(1)[0], VOICES * 500);
    for (int i = 0; i < VOICES * 2; i++) {
        CHECK(play(looped(&g_soft_pcm)) > 0);
    }
    const int16_t *out = pull(RELEASE + 5);
    size_t wrong = 0;
    for (int i = 0; i < (int)RELEASE + 5; i++) {
        int left = i < (int)RELEASE ? (int)RELEASE - 1 - i : 0;
        int expected = VOICES * 500 + (VOICES + 1) * (500 * left / (int)RELEASE);
        wrong += out[(size_t)i * 2] != expected ? 1u : 0u;
    }
    CHECK_EQ(wrong, 0u);
}

int main(void) {
    test_begin();
    test_release_frames();
    check_release(0, RELEASE);
    check_release(1, 1);
    check_release(100000, 800);
    test_release_of_one_shot();
    test_release_and_hold();
    test_steal_choice();
    test_mixer_steals();
    test_steal_hears_class_volume();
    test_steals_beyond_the_tails();
    motech_soft_mixer_destroy(g_mixer);
    return test_finish();
}
