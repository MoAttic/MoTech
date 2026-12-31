#include "check.h"
#include "motech/audio.h"
#include "motech/audio_options.h"
#include "test_cvars.h"

/* A mocked output backend with two devices. */
typedef struct FakeOutput {
    const char *keys[3];
    size_t devices;
    uint32_t layouts;
    MoTechAudioOutputConfig config; /* device points into device[] */
    char device[MOTECH_AUDIO_OPTION_TEXT_MAX];
    bool muted;
    int applies;
    int mutes;
    int apply_status;
    int mute_status;
} FakeOutput;

/* A game's own option state. */
typedef struct Game {
    float reverb;
    bool subtitles;
    size_t mix; /* 0 tv, 1 cinema */
    int sets;
    int set_status;
} Game;

typedef struct Refusals {
    int count;
    int status;
    char id[64];
} Refusals;

static FakeOutput g_fake;
static Game g_game;
static Refusals g_refusals;
static MoTechCvarRegistry *g_cvars;
static MoTechSoftMixer *g_mixer;
static MoTechAudioOptions *g_options;

static size_t fake_count(void *self) {
    return ((FakeOutput *)self)->devices;
}

static const char *fake_key(void *self, size_t i) {
    return ((FakeOutput *)self)->keys[i];
}

static uint32_t fake_layouts(void *self) {
    return ((FakeOutput *)self)->layouts;
}

static int fake_apply(void *self, const MoTechAudioOutputConfig *config) {
    FakeOutput *f = (FakeOutput *)self;
    if (f->apply_status != MOTECH_OK) {
        return f->apply_status;
    }
    f->applies++;
    f->config = *config;
    f->device[0] = 0;
    test_append(f->device, sizeof(f->device), config->device);
    f->config.device = f->device;
    return MOTECH_OK;
}

static int fake_mute(void *self, bool muted) {
    FakeOutput *f = (FakeOutput *)self;
    if (f->mute_status != MOTECH_OK) {
        return f->mute_status;
    }
    f->mutes++;
    f->muted = muted;
    return MOTECH_OK;
}

static const MoTechAudioOutputApi g_output = {&g_fake,      fake_count, fake_key, fake_key,
                                              fake_layouts, fake_apply, fake_mute};

static void refused(void *user, const char *id, const char *text, int status) {
    Refusals *r = (Refusals *)user;
    (void)text;
    r->count++;
    r->status = status;
    r->id[0] = 0;
    test_append(r->id, sizeof(r->id), id);
}

static float reverb_get(void *user) {
    return ((Game *)user)->reverb;
}

static int reverb_set(void *user, float value) {
    Game *g = (Game *)user;
    if (g->set_status == MOTECH_OK) {
        g->sets++;
        g->reverb = value;
    }
    return g->set_status;
}

static bool subtitles_get(void *user) {
    return ((Game *)user)->subtitles;
}

static int subtitles_set(void *user, bool on) {
    ((Game *)user)->subtitles = on;
    return MOTECH_OK;
}

static size_t mix_count(void *user) {
    (void)user;
    return 2;
}

static const char *mix_key(void *user, size_t i) {
    (void)user;
    return i == 0 ? "tv" : "cinema";
}

static size_t mix_get(void *user) {
    return ((Game *)user)->mix;
}

static int mix_set(void *user, size_t i) {
    ((Game *)user)->mix = i;
    return MOTECH_OK;
}

static const MoTechAudioOptionDesc g_reverb = {
    .id = "reverb",
    .label = "Reverb",
    .cvar = "g_reverb",
    .kind = MOTECH_AUDIO_OPTION_SLIDER,
    .user = &g_game,
    .slider = {0.0f, 1.0f, 0.25f, reverb_get, reverb_set}};
static const MoTechAudioOptionDesc g_subtitles = {.id = "subtitles",
                                                  .label = "Subtitles",
                                                  .kind = MOTECH_AUDIO_OPTION_TOGGLE,
                                                  .user = &g_game,
                                                  .toggle = {subtitles_get, subtitles_set}};
static const MoTechAudioOptionDesc g_mix = {
    .id = "mix",
    .label = "Mix",
    .cvar = "g_mix",
    .kind = MOTECH_AUDIO_OPTION_CHOICE,
    .user = &g_game,
    .choice = {mix_count, mix_key, mix_key, mix_get, mix_set}};

static MoTechAudioOptionsDesc host_desc(void) {
    return (MoTechAudioOptionsDesc){
        .cvars = g_cvars,
        .output = &g_output,
        .opened = {"speakers", MOTECH_SPEAKERS_STEREO, false, MOTECH_AUDIO_LATENCY_BALANCED},
        .focused = true,
        .mute_unfocused = true,
        .refused = refused,
        .refused_user = &g_refusals,
    };
}

static void teardown(void) {
    motech_audio_options_destroy(g_options);
    motech_soft_mixer_destroy(g_mixer);
    motech_cvar_registry_destroy(g_cvars);
    g_options = nullptr;
    g_mixer = nullptr;
    g_cvars = nullptr;
}

/* A fresh backend, registry and mixer, without a table. */
static void reset(void) {
    teardown();
    g_fake = (FakeOutput){.keys = {"speakers", "headset", "hdmi"},
                          .devices = 2,
                          .layouts = (1u << (unsigned)MOTECH_SPEAKERS_HEADPHONES) |
                                     (1u << (unsigned)MOTECH_SPEAKERS_STEREO) |
                                     (1u << (unsigned)MOTECH_SPEAKERS_SURROUND71)};
    g_game = (Game){.reverb = 0.5f};
    g_refusals = (Refusals){0};
    g_cvars = motech_cvar_registry_create();
    g_mixer = motech_soft_mixer_create(8000, g_cvars, MOTECH_AUDIO_CEILING);
}

static void open_table(void) {
    MoTechAudioOptionsDesc d = host_desc();
    CHECK_EQ(motech_audio_options_create(&d, &g_options), MOTECH_OK);
}

static void fresh(void) {
    reset();
    open_table();
}

static const char *saved(const char *name) {
    const MoTechCvar *c = motech_cvar_find(g_cvars, name);
    return c ? c->string : "";
}

static float value(const char *id) {
    float v = -1.0f;
    CHECK_EQ(motech_audio_options_value(g_options, id, &v), MOTECH_OK);
    return v;
}

static int set(const char *id, float v) {
    return motech_audio_options_set(g_options, id, v);
}

static int nudge(const char *id, int direction) {
    return motech_audio_options_nudge(g_options, id, direction);
}

static int type(const char *name, const char *text) {
    return motech_cvar_set(g_cvars, name, text);
}

static int16_t mixed(uint32_t audio_class) {
    static int16_t one[] = {1000};
    static const MoTechPcm pcm = {one, 1, 1, 8000};
    const MoTechAudioApi *api = motech_soft_mixer_api(g_mixer);
    MoTechPlayDesc d = {.pcm = &pcm, .audio_class = audio_class, .gain = 1.0f, .loop = true};
    int voice = api->play_pcm(api->self, &d);
    int16_t out[2] = {0};
    CHECK_EQ(api->mix_frames(api->self, out, 1), 1);
    CHECK_EQ(api->stop_voice(api->self, voice), MOTECH_OK);
    int16_t release[2 * 40]; /* 5 ms at 8000 Hz */
    CHECK_EQ(api->mix_frames(api->self, release, 40), 40);
    return out[0];
}

static void test_engine_table(void) {
    fresh();
    static const char *const ids[] = {"s_volume",      "s_sfxvolume",     "s_musicvolume",
                                      "s_voicevolume", "s_device",        "s_speakers",
                                      "s_spatial",     "s_muteunfocused", "s_latency"};
    CHECK_EQ(motech_audio_options_count(g_options), sizeof(ids) / sizeof(ids[0]));
    for (size_t i = 0; i < sizeof(ids) / sizeof(ids[0]); i++) {
        const MoTechAudioOptionDesc *d = motech_audio_options_at(g_options, i);
        CHECK(d != nullptr && strcmp(d->id, ids[i]) == 0);
        CHECK(motech_audio_options_find(g_options, ids[i]) == d);
        CHECK(test_cvar(g_cvars, ids[i])->flags & MOTECH_CVAR_ARCHIVE);
    }
    CHECK(motech_audio_options_at(g_options, 9) == nullptr);
    CHECK_STR(saved("s_device"), "speakers");
    CHECK_STR(saved("s_speakers"), "stereo");
    CHECK_STR(saved("s_latency"), "balanced");
    CHECK_STR(saved("s_muteunfocused"), "1");
    CHECK_EQ(g_fake.applies, 0);
    CHECK_EQ(g_fake.mutes, 1);
    CHECK_EQ(motech_audio_options_load(g_options), 0);
    CHECK_EQ(g_fake.applies, 0);
}

static void test_volumes_are_live(void) {
    fresh();
    CHECK_EQ(set("s_volume", 1.0f), MOTECH_OK);
    CHECK_EQ(set("s_sfxvolume", 0.5f), MOTECH_OK);
    CHECK_EQ(set("s_voicevolume", 0.25f), MOTECH_OK);
    CHECK_EQ(set("s_musicvolume", 0.0f), MOTECH_OK);
    CHECK_EQ(mixed(MOTECH_AUDIO_SFX), 500);
    CHECK_EQ(mixed(MOTECH_AUDIO_VOICE), 250);
    CHECK_EQ(mixed(MOTECH_AUDIO_MUSIC), 0);
    CHECK_EQ(nudge("s_sfxvolume", 1), MOTECH_OK);
    CHECK_STR(saved("s_sfxvolume"), "0.55");
    CHECK_EQ(type("s_volume", "0"), MOTECH_OK);
    CHECK_EQ(mixed(MOTECH_AUDIO_SFX), 0);
    CHECK_EQ(nudge("s_volume", -1), MOTECH_OK);
    CHECK(value("s_volume") == 0.0f);
    CHECK_EQ(set("s_volume", 1.5f), MOTECH_ERR_INVALID);
    CHECK_EQ(set("s_volume", NAN), MOTECH_ERR_INVALID);
    CHECK_EQ(type("s_volume", "loud"), MOTECH_OK);
    CHECK_STR(saved("s_volume"), "0");
    CHECK_EQ(g_refusals.count, 1);
    CHECK_EQ(g_refusals.status, MOTECH_ERR_INVALID);
}

static void test_output_is_live(void) {
    fresh();
    CHECK_EQ(set("s_device", 1.0f), MOTECH_OK);
    CHECK_STR(g_fake.config.device, "headset");
    CHECK_STR(saved("s_device"), "headset");
    CHECK_EQ(g_fake.applies, 1);
    CHECK_EQ(type("s_speakers", "auto"), MOTECH_OK); /* not rendered yet, so refused */
    CHECK_STR(saved("s_speakers"), "stereo");
    g_refusals = (Refusals){0};
    CHECK_EQ(type("s_speakers", "surround71"), MOTECH_OK);
    CHECK_EQ(g_fake.config.speakers, (uint32_t)MOTECH_SPEAKERS_SURROUND71);
    CHECK(value("s_speakers") == 2.0f); /* 5.1 is not rendered, so it is not listed */
    CHECK_EQ(nudge("s_speakers", 1), MOTECH_OK);
    CHECK_STR(saved("s_speakers"), "headphones");
    g_fake.layouts |= 1u << (unsigned)MOTECH_SPEAKERS_AUTO;
    CHECK_EQ(type("s_speakers", "auto"), MOTECH_OK);
    CHECK_EQ(g_fake.config.speakers, (uint32_t)MOTECH_SPEAKERS_AUTO);
    CHECK(value("s_speakers") == 0.0f);
    CHECK_EQ(nudge("s_spatial", 1), MOTECH_OK);
    CHECK(g_fake.config.spatial);
    CHECK_STR(saved("s_spatial"), "1");
    CHECK_EQ(set("s_latency", 0.0f), MOTECH_OK);
    CHECK_EQ(g_fake.config.latency, (uint32_t)MOTECH_AUDIO_LATENCY_LOW);
    CHECK_STR(g_fake.config.device, "headset");
    CHECK_EQ(set("s_latency", 1.5f), MOTECH_ERR_INVALID);
    CHECK_EQ(set("s_device", 2.0f), MOTECH_ERR_INVALID);

    g_fake.apply_status = MOTECH_ERR_UNSUPPORTED;
    CHECK_EQ(set("s_spatial", 0.0f), MOTECH_ERR_UNSUPPORTED);
    CHECK_STR(saved("s_spatial"), "1");
    CHECK(value("s_spatial") == 1.0f);
    CHECK_EQ(type("s_latency", "safe"), MOTECH_OK);
    CHECK_STR(saved("s_latency"), "low");
    CHECK_STR(g_refusals.id, "s_latency");
    CHECK_EQ(g_refusals.count, 1);
}

static void test_focus_mute(void) {
    fresh();
    CHECK_EQ(motech_audio_options_set_focus(g_options, false), MOTECH_OK);
    CHECK(g_fake.muted);
    CHECK_EQ(set("s_muteunfocused", 0.0f), MOTECH_OK);
    CHECK(!g_fake.muted);
    CHECK_EQ(type("s_muteunfocused", "1"), MOTECH_OK);
    CHECK(g_fake.muted);
    CHECK_EQ(motech_audio_options_set_focus(g_options, true), MOTECH_OK);
    CHECK(!g_fake.muted);
    g_fake.mute_status = MOTECH_ERR_IO;
    CHECK_EQ(motech_audio_options_set_focus(g_options, false), MOTECH_ERR_IO);
}

static void test_saved_values_load(void) {
    reset();
    CHECK(motech_cvar_register(g_cvars, "s_device", "hdmi", MOTECH_CVAR_ARCHIVE) != nullptr);
    CHECK(motech_cvar_register(g_cvars, "s_latency", "safe", 0) != nullptr);
    CHECK(motech_cvar_register(g_cvars, "g_reverb", "0.75", MOTECH_CVAR_ARCHIVE) != nullptr);
    CHECK(motech_cvar_register(g_cvars, "g_mix", "cinema", MOTECH_CVAR_ARCHIVE) != nullptr);
    open_table();
    CHECK_EQ(motech_audio_options_register(g_options, &g_reverb), MOTECH_OK);
    CHECK_EQ(motech_audio_options_register(g_options, &g_mix), MOTECH_OK);
    CHECK_EQ(g_fake.applies, 0);
    CHECK_EQ(motech_audio_options_load(g_options), 1); /* hdmi is not plugged in */
    CHECK_STR(g_refusals.id, "s_device");
    CHECK_EQ(g_refusals.status, MOTECH_ERR_NOT_FOUND);
    CHECK_STR(saved("s_device"), "hdmi");
    CHECK_EQ(g_fake.config.latency, (uint32_t)MOTECH_AUDIO_LATENCY_SAFE);
    CHECK(test_cvar(g_cvars, "s_latency")->flags & MOTECH_CVAR_ARCHIVE);
    CHECK(g_game.reverb == 0.75f);
    CHECK_EQ(g_game.mix, 1u);
    g_fake.devices = 3;
    CHECK_EQ(motech_audio_options_load(g_options), 0);
    CHECK_STR(g_fake.config.device, "hdmi");
    g_fake.devices = 1; /* unplugged while open */
    float v = -1.0f;
    CHECK_EQ(motech_audio_options_value(g_options, "s_device", &v), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(nudge("s_device", 1), MOTECH_OK);
    CHECK_STR(saved("s_device"), "speakers");
}

static void test_game_options(void) {
    fresh();
    CHECK_EQ(motech_audio_options_register(g_options, &g_reverb), MOTECH_OK);
    CHECK_EQ(motech_audio_options_register(g_options, &g_subtitles), MOTECH_OK);
    CHECK_EQ(motech_audio_options_register(g_options, &g_mix), MOTECH_OK);
    CHECK_STR(saved("g_reverb"), "0.5");
    CHECK_STR(saved("g_mix"), "tv");
    CHECK_EQ(set("reverb", 1.0f), MOTECH_OK);
    CHECK_STR(saved("g_reverb"), "1");
    CHECK_EQ(g_game.sets, 1);
    CHECK_EQ(type("g_reverb", "0.25"), MOTECH_OK);
    CHECK(g_game.reverb == 0.25f);
    CHECK_EQ(nudge("subtitles", -1), MOTECH_OK);
    CHECK(g_game.subtitles);
    CHECK_EQ(nudge("mix", -1), MOTECH_OK);
    CHECK_STR(saved("g_mix"), "cinema");
    CHECK_EQ(nudge("mix", 0), MOTECH_ERR_INVALID);
    CHECK_EQ(nudge("nothing", 1), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(set("nothing", 0.0f), MOTECH_ERR_NOT_FOUND);
    g_game.set_status = MOTECH_ERR_IO;
    CHECK_EQ(set("reverb", 0.75f), MOTECH_ERR_IO);
    CHECK_STR(saved("g_reverb"), "0.25");

    motech_audio_options_destroy(g_options);
    g_options = nullptr;
    CHECK_EQ(type("g_reverb", "0.9"), MOTECH_OK); /* nothing watches any more */
    CHECK(g_game.reverb == 0.25f);
}

static void test_registration_fails_fast(void) {
    fresh();
    MoTechAudioOptionDesc d = g_reverb;
    d.slider.step = 0.0f;
    CHECK_EQ(motech_audio_options_register(g_options, &d), MOTECH_ERR_INVALID);
    d = g_reverb;
    d.label = nullptr;
    CHECK_EQ(motech_audio_options_register(g_options, &d), MOTECH_ERR_INVALID);
    d = g_reverb;
    d.kind = 99;
    CHECK_EQ(motech_audio_options_register(g_options, &d), MOTECH_ERR_INVALID);
    d = g_reverb;
    d.id = "s_volume";
    CHECK_EQ(motech_audio_options_register(g_options, &d), MOTECH_ERR_EXISTS);
    d = g_reverb;
    d.cvar = "S_VOLUME";
    CHECK_EQ(motech_audio_options_register(g_options, &d), MOTECH_ERR_EXISTS);
    d.cvar = "g_locked";
    CHECK(motech_cvar_register(g_cvars, "g_locked", "1", MOTECH_CVAR_READONLY) != nullptr);
    CHECK_EQ(motech_audio_options_register(g_options, &d), MOTECH_ERR_INVALID);
    g_game.mix = 2;
    CHECK_EQ(motech_audio_options_register(g_options, &g_mix), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_audio_options_count(g_options), 9u);

    static char ids[MOTECH_AUDIO_OPTIONS_MAX][8];
    d = g_subtitles;
    for (size_t i = 9; i < MOTECH_AUDIO_OPTIONS_MAX; i++) {
        ids[i][0] = (char)('a' + i / 26);
        ids[i][1] = (char)('a' + i % 26);
        d.id = ids[i];
        CHECK_EQ(motech_audio_options_register(g_options, &d), MOTECH_OK);
    }
    d.id = "one_more";
    CHECK_EQ(motech_audio_options_register(g_options, &d), MOTECH_ERR_FULL);
}

static void test_create_fails_fast(void) {
    reset();
    MoTechAudioOptions *o = nullptr;
    MoTechAudioOptionsDesc d = host_desc();
    d.refused = nullptr;
    CHECK_EQ(motech_audio_options_create(&d, &o), MOTECH_ERR_INVALID);
    d = host_desc();
    d.opened.device = "hdmi";
    CHECK_EQ(motech_audio_options_create(&d, &o), MOTECH_ERR_INVALID);
    d = host_desc();
    d.opened.speakers = MOTECH_SPEAKERS_SURROUND51;
    CHECK_EQ(motech_audio_options_create(&d, &o), MOTECH_ERR_INVALID);
    d = host_desc();
    MoTechAudioOutputApi broken = g_output;
    broken.set_muted = nullptr;
    d.output = &broken;
    CHECK_EQ(motech_audio_options_create(&d, &o), MOTECH_ERR_INVALID);
    d = host_desc();
    g_fake.mute_status = MOTECH_ERR_IO;
    CHECK_EQ(motech_audio_options_create(&d, &o), MOTECH_ERR_IO);
    g_fake.mute_status = MOTECH_OK;
    MoTechCvarRegistry *bare = motech_cvar_registry_create();
    d.cvars = bare;
    CHECK_EQ(motech_audio_options_create(&d, &o), MOTECH_ERR_NOT_FOUND);
    CHECK(o == nullptr);
    motech_cvar_registry_destroy(bare);
}

int main(void) {
    test_begin();
    test_engine_table();
    test_volumes_are_live();
    test_output_is_live();
    test_focus_mute();
    test_saved_values_load();
    test_game_options();
    test_registration_fails_fast();
    test_create_fails_fast();
    teardown();
    return test_finish();
}
