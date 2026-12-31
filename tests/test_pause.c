#include <string.h>

#include "check.h"
#include "motech/audio.h"
#include "motech/engine.h"
#include "motech/mailbox.h"
#include "motech/pause.h"
#include "motech/tick.h"

/*
 * The pause contract: solo freeze, networked overlay, held gameplay sound with live UI cues,
 * rumble cuts and single steps on the real engine clock with its saved state.
 */

enum { RATE = 8000, PCM_FRAMES = 4, LEVEL = 1000, STATE_BYTES = 4096 };

static constexpr double TICK_SECONDS = 1.0 / 64.0;

/* A fake game: one counter that every tick moves. */
typedef struct Game {
    uint32_t place;
    MoTechStatePart part;
} Game;

static int game_init(void *, const MoTechHost *) {
    return MOTECH_OK;
}
static void game_shutdown(void *) {
}
static void game_tick(void *self, double) {
    Game *g = self;
    g->place = g->place * 31u + 1u;
}
static void game_render(void *, double) {
}
static void game_input(void *, const MoTechInputEvent *) {
}
static void game_reseed(void *, uint64_t) {
}
static void game_event(void *, const MoTechTickEvent *) {
}
static int place_save(void *self, void *bytes, size_t capacity, size_t *size) {
    CHECK(capacity >= sizeof(uint32_t));
    motech_state_put_u32(bytes, *(const uint32_t *)self);
    *size = sizeof(uint32_t);
    return MOTECH_OK;
}
static int place_restore(void *self, const void *bytes, size_t size) {
    *(uint32_t *)self = motech_state_get_u32(bytes);
    return size == sizeof(uint32_t) ? MOTECH_OK : MOTECH_ERR_FORMAT;
}
static int place_hash(void *self, uint64_t *out) {
    *out = *(const uint32_t *)self;
    return MOTECH_OK;
}
static int game_state(void *self, MoTechStateSet *out) {
    Game *g = self;
    g->part = (MoTechStatePart){.name = "place",
                                .self = &g->place,
                                .max_bytes = sizeof(uint32_t),
                                .save = place_save,
                                .restore = place_restore,
                                .hash = place_hash};
    *out = (MoTechStateSet){.parts = &g->part, .count = 1};
    return MOTECH_OK;
}
static uint64_t fixed_entropy(void *) {
    return 7;
}
static void quiet(void *, int, const char *) {
}

/* The simulation side of a host: the pause drives the engine clock. */
static int frame(MoTechEngine *engine, const MoTechPause *now, uint64_t *taken) {
    motech_engine_set_paused(engine, motech_pause_outputs(now).sim_frozen);
    while (motech_pause_take_step(now, taken)) {
        CHECK_EQ(motech_engine_step(engine), MOTECH_OK);
    }
    return motech_engine_advance(engine, TICK_SECONDS);
}

static uint64_t state_hash(MoTechEngine *engine) {
    MoTechStateSet set;
    MoTechStateHash hash = {0};
    CHECK_EQ(motech_engine_state(engine, &set), MOTECH_OK);
    CHECK_EQ(motech_state_hash(&set, &hash), MOTECH_OK);
    return hash.total;
}

/* A value no enumerator names, made from bytes as a damaged caller would pass it. */
static MoTechPauseSession unknown_session(int value) {
    MoTechPauseSession session;
    memcpy(&session, &value, sizeof session);
    return session;
}

static MoTechPauseReason unknown_reason(int value) {
    MoTechPauseReason reason;
    memcpy(&reason, &value, sizeof reason);
    return reason;
}

static void test_refusals(void) {
    MoTechPause p = {0};
    uint64_t cursor = 0;
    CHECK_EQ(motech_pause_init(nullptr, MOTECH_PAUSE_SOLO), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_pause_init(&p, unknown_session(0)), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_pause_set(&p, MOTECH_PAUSE_MENU, true), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_pause_set_session(&p, MOTECH_PAUSE_SOLO), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_pause_step(nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_pause_init(&p, MOTECH_PAUSE_SOLO), MOTECH_OK);
    CHECK_EQ(motech_pause_set(&p, unknown_reason(0), true), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_pause_set(&p, unknown_reason(3), true), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_pause_set(&p, unknown_reason(16), true), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_pause_set_session(&p, unknown_session(3)), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_pause_step(&p), MOTECH_ERR_INVALID);
    CHECK(!motech_pause_take_step(&p, nullptr));
    CHECK(!motech_pause_take_step(nullptr, &cursor));
    CHECK(!motech_pause_take_rumble_cut(&p, nullptr));
    CHECK(!motech_pause_take_rumble_cut(nullptr, &cursor));
    CHECK_EQ(p.reasons, 0u);
}

static void test_solo(void) {
    static const MoTechPauseReason reasons[] = {MOTECH_PAUSE_MENU, MOTECH_PAUSE_CONSOLE,
                                                MOTECH_PAUSE_FOCUS_LOST, MOTECH_PAUSE_TOGGLE};
    MoTechPause p;
    CHECK_EQ(motech_pause_init(&p, MOTECH_PAUSE_SOLO), MOTECH_OK);
    MoTechPauseOutputs o = motech_pause_outputs(&p);
    CHECK(!o.ui_overlay_open && !o.sim_frozen && !o.gameplay_audio_hold && !o.capture_release);
    CHECK(o.rumble_allowed);
    for (size_t i = 0; i < sizeof reasons / sizeof reasons[0]; i++) {
        CHECK_EQ(motech_pause_set(&p, reasons[i], true), MOTECH_OK);
        o = motech_pause_outputs(&p);
        CHECK_EQ(o.ui_overlay_open, reasons[i] != MOTECH_PAUSE_FOCUS_LOST);
        CHECK(o.sim_frozen && o.gameplay_audio_hold && o.capture_release && !o.rumble_allowed);
        CHECK_EQ(motech_pause_set(&p, reasons[i], false), MOTECH_OK);
        CHECK(!motech_pause_outputs(&p).sim_frozen);
    }
    /* one reason that clears leaves the others in force */
    CHECK_EQ(motech_pause_set(&p, MOTECH_PAUSE_MENU, true), MOTECH_OK);
    CHECK_EQ(motech_pause_set(&p, MOTECH_PAUSE_FOCUS_LOST, true), MOTECH_OK);
    CHECK_EQ(motech_pause_set(&p, MOTECH_PAUSE_MENU, false), MOTECH_OK);
    CHECK(motech_pause_outputs(&p).sim_frozen);
}

static void test_networked(void) {
    MoTechPause p;
    CHECK_EQ(motech_pause_init(&p, MOTECH_PAUSE_NETWORKED), MOTECH_OK);
    CHECK_EQ(motech_pause_set(&p, MOTECH_PAUSE_MENU, true), MOTECH_OK);
    const MoTechPauseOutputs o = motech_pause_outputs(&p);
    CHECK(o.ui_overlay_open && !o.sim_frozen && o.gameplay_audio_hold && o.capture_release);
    CHECK(!o.rumble_allowed);
    CHECK_EQ(motech_pause_step(&p), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_pause_set_session(&p, MOTECH_PAUSE_SOLO), MOTECH_OK);
    CHECK(motech_pause_outputs(&p).sim_frozen);
}

static void test_rumble_cut(void) {
    MoTechPause p;
    uint64_t seen = 0;
    CHECK_EQ(motech_pause_init(&p, MOTECH_PAUSE_SOLO), MOTECH_OK);
    CHECK(!motech_pause_take_rumble_cut(&p, &seen));
    CHECK_EQ(motech_pause_set(&p, MOTECH_PAUSE_FOCUS_LOST, true), MOTECH_OK);
    CHECK(motech_pause_take_rumble_cut(&p, &seen));
    CHECK(!motech_pause_take_rumble_cut(&p, &seen));
    CHECK_EQ(motech_pause_set(&p, MOTECH_PAUSE_MENU, true), MOTECH_OK);
    CHECK(!motech_pause_take_rumble_cut(&p, &seen)); /* the motors are still stopped */
    /* a pause that begins and ends between two polls still stops the motors */
    CHECK_EQ(motech_pause_set(&p, MOTECH_PAUSE_MENU, false), MOTECH_OK);
    CHECK_EQ(motech_pause_set(&p, MOTECH_PAUSE_FOCUS_LOST, false), MOTECH_OK);
    CHECK_EQ(motech_pause_set(&p, MOTECH_PAUSE_TOGGLE, true), MOTECH_OK);
    CHECK_EQ(motech_pause_set(&p, MOTECH_PAUSE_TOGGLE, false), MOTECH_OK);
    CHECK(motech_pause_outputs(&p).rumble_allowed);
    CHECK(motech_pause_take_rumble_cut(&p, &seen));
}

static int play(const MoTechAudioApi *api, const MoTechPcm *pcm, uint32_t audio_class, bool loop) {
    const MoTechPlayDesc desc = {
        .pcm = pcm, .audio_class = audio_class, .gain = 1.0f, .loop = loop};
    return api->play_pcm(api->self, &desc);
}

static int next_left(const MoTechAudioApi *api) {
    int16_t out[2] = {0};
    CHECK_EQ(api->mix_frames(api->self, out, 1), 1);
    return out[0];
}

static void test_audio_hold(void) {
    int16_t ramp[PCM_FRAMES] = {LEVEL, 2 * LEVEL, 3 * LEVEL, 4 * LEVEL};
    const MoTechPcm pcm = {ramp, PCM_FRAMES, 1, RATE};
    MoTechSoftMixer *mixer = motech_soft_mixer_create(RATE, nullptr, MOTECH_AUDIO_CEILING);
    const MoTechAudioApi *api = motech_soft_mixer_api(mixer);
    CHECK(api != nullptr);
    const int loop = play(api, &pcm, MOTECH_AUDIO_SFX, true);
    CHECK_EQ(next_left(api), LEVEL);
    CHECK_EQ(api->set_gameplay_hold(api->self, true), MOTECH_OK);
    CHECK_EQ(next_left(api), 0);
    CHECK_EQ(next_left(api), 0);
    /* a gameplay one shot is over at once, and its id is its own */
    const int missed = play(api, &pcm, MOTECH_AUDIO_VOICE, false);
    CHECK(missed > loop);
    CHECK_EQ(api->stop_voice(api->self, missed), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(motech_soft_mixer_active_voices(mixer), 1u);
    /* UI cues and music play on */
    CHECK(play(api, &pcm, MOTECH_AUDIO_UI, false) > missed);
    CHECK_EQ(next_left(api), LEVEL);
    CHECK(play(api, &pcm, MOTECH_AUDIO_MUSIC, false) > 0);
    CHECK_EQ(next_left(api), 2 * LEVEL + LEVEL);
    /* the held loop resumes where it stopped */
    CHECK_EQ(api->set_gameplay_hold(api->self, false), MOTECH_OK);
    CHECK_EQ(next_left(api), 2 * LEVEL + 3 * LEVEL + 2 * LEVEL);
    CHECK_EQ(api->set_gameplay_hold(nullptr, true), MOTECH_ERR_INVALID);
    motech_soft_mixer_destroy(mixer);
}

static void test_engine_steps(void) {
    Game game = {0};
    const MoTechEngineConfig config = {.table = MOTECH_TABLE_HEADER(MoTechEngineConfig),
                                       .tick_rate = {64, MOTECH_NS_PER_SECOND},
                                       .log = quiet,
                                       .entropy = fixed_entropy};
    const MoTechGameModApi mod = {.table = MOTECH_TABLE_HEADER(MoTechGameModApi),
                                  .self = &game,
                                  .init = game_init,
                                  .shutdown = game_shutdown,
                                  .tick = game_tick,
                                  .render = game_render,
                                  .on_input = game_input,
                                  .reseed = game_reseed,
                                  .state = game_state,
                                  .on_event = game_event};
    const MoTechPluginInfo info = {.table = MOTECH_TABLE_HEADER(MoTechPluginInfo),
                                   .kind = MOTECH_PLUGIN_GAMEMOD,
                                   .api_size = sizeof mod,
                                   .name = "game",
                                   .api = &mod};
    MoTechEngine *engine = motech_engine_create(&config);
    CHECK(engine != nullptr);
    CHECK_EQ(motech_engine_register_plugin(engine, &info), MOTECH_OK);
    CHECK_EQ(motech_engine_boot(engine), MOTECH_OK);

    MoTechPause owner;
    CHECK_EQ(motech_pause_init(&owner, MOTECH_PAUSE_SOLO), MOTECH_OK);
    MoTechMailbox *box = motech_mailbox_create(&owner, sizeof owner);
    MoTechPause now;
    uint64_t taken = 0;
    CHECK_EQ(motech_mailbox_read(box, &now, sizeof now), MOTECH_OK);
    CHECK_EQ(frame(engine, &now, &taken), 1);

    /* a step of a freeze that ended before the simulation saw it never runs */
    CHECK_EQ(motech_pause_set(&owner, MOTECH_PAUSE_TOGGLE, true), MOTECH_OK);
    CHECK_EQ(motech_pause_step(&owner), MOTECH_OK);
    CHECK_EQ(motech_pause_set(&owner, MOTECH_PAUSE_TOGGLE, false), MOTECH_OK);
    CHECK_EQ(motech_pause_set(&owner, MOTECH_PAUSE_TOGGLE, true), MOTECH_OK);
    CHECK_EQ(motech_mailbox_publish(box, &owner, sizeof owner), MOTECH_OK);
    CHECK_EQ(motech_mailbox_read(box, &now, sizeof now), MOTECH_OK);
    CHECK_EQ(frame(engine, &now, &taken), 0);
    CHECK_EQ(motech_engine_tick_count(engine), 1u);

    MoTechStateSet set;
    static uint8_t saved[STATE_BYTES];
    size_t size = 0;
    CHECK_EQ(motech_engine_state(engine, &set), MOTECH_OK);
    CHECK_EQ(motech_state_save(&set, saved, sizeof saved, &size), MOTECH_OK);
    CHECK_EQ(motech_pause_step(&owner), MOTECH_OK);
    CHECK_EQ(frame(engine, &owner, &taken), 0);
    CHECK_EQ(frame(engine, &owner, &taken), 0); /* one request runs one tick */
    CHECK_EQ(motech_engine_tick_count(engine), 2u);
    const uint64_t stepped = state_hash(engine);

    /* the saved state steps to the same result again, and a restore keeps the pause */
    CHECK_EQ(motech_engine_state(engine, &set), MOTECH_OK);
    CHECK_EQ(motech_state_restore(&set, saved, size), MOTECH_OK);
    CHECK(motech_engine_paused(engine));
    CHECK_EQ(motech_pause_step(&owner), MOTECH_OK);
    CHECK_EQ(frame(engine, &owner, &taken), 0);
    CHECK_EQ(state_hash(engine), stepped);

    CHECK_EQ(motech_pause_set(&owner, MOTECH_PAUSE_TOGGLE, false), MOTECH_OK);
    CHECK_EQ(frame(engine, &owner, &taken), 1); /* no time was kept */
    motech_mailbox_destroy(box);
    motech_engine_destroy(engine);
}

int main(void) {
    test_begin();
    test_refusals();
    test_solo();
    test_networked();
    test_rumble_cut();
    test_audio_hold();
    test_engine_steps();
    return test_finish();
}
