#include "check.h"
#include "motech/engine.h"
#include "motech/shared_random.h"
#include "test_cvars.h"

/* Tick inputs, the recorder, pause and step, events, the clock guard and the engine state. */

enum { LOG_TICKS = 64, INPUTS_KEPT = 64, SOUND = 7 };

/* A small game: a counter that keys, a command and a cvar move, and one random draw per tick. */
typedef struct Game {
    MoTechSharedRandom shared;
    uint32_t place;
    const MoTechHost *host;
    const MoTechCvar *speed;
    int ticks;
    int views;
    int sounds;
    uint64_t last_sound;
    bool reads_clock;
    bool sends;
    bool sends_last; /* emit for the tick number that names no tick */
    uint32_t burst;  /* emit this many ticks full of events, and one more event */
    int emitted;
    MoTechStatePart parts[2];
    int bad_state;
} Game;

/* The inputs of every tick that the engine ran by itself. */
typedef struct Tape {
    MoTechTickEntry inputs[INPUTS_KEPT];
    size_t counts[LOG_TICKS];
    size_t total;
} Tape;

static void cmd_jump(MoTechConsole *, void *user, int argc, const char *const *argv) {
    Game *g = user;
    g->place += argc > 1 ? (uint32_t)strlen(argv[1]) : 1000;
}

static int game_init(void *self, const MoTechHost *host) {
    Game *g = self;
    g->host = host;
    g->speed = host->cvar_register(host, "g_speed", "1", MOTECH_CVAR_SIMULATION);
    return host->cmd_register_simulation(host, "jump", cmd_jump, g, "moves the counter");
}
static void game_shutdown(void *) {
}
static void game_tick(void *self, double) {
    Game *g = self;
    motech_shared_random_advance(&g->shared);
    g->place = g->place * 31u + (uint32_t)g->speed->integer +
               motech_rng_next_u32(motech_shared_random_authority(&g->shared)) % 5u;
    g->ticks++;
    if (g->reads_clock) {
        CHECK(isnan((float)g->host->clock(g->host)));
    }
    if (g->sends) {
        const MoTechTickEvent sound = {.tick = g->host->tick(g->host), .kind = SOUND};
        g->emitted = g->host->emit(g->host, &sound);
        CHECK_EQ(g->host->emit(g->host, &sound), MOTECH_OK); /* the same event is no new one */
    }
    if (g->burst > 0) {
        MoTechTickEvent sound = {.tick = g->host->tick(g->host), .kind = SOUND};
        for (uint32_t t = 0; t < g->burst; t++, sound.tick++) {
            for (sound.serial = 0; sound.serial < MOTECH_TICK_EVENTS_MAX; sound.serial++) {
                CHECK_EQ(g->host->emit(g->host, &sound), MOTECH_OK);
            }
        }
        /* one more event, for the last tick when it alone is full and else for a fresh one */
        sound.tick -= g->burst == 1 ? 1 : 0;
        sound.serial = 0;
        sound.entity = 1;
        g->emitted = g->host->emit(g->host, &sound);
        CHECK_EQ(g->host->emit(g->host, nullptr), MOTECH_ERR_INVALID);
    }
    if (g->sends_last) {
        const MoTechTickEvent sound = {.tick = UINT64_MAX, .kind = SOUND};
        g->emitted = g->host->emit(g->host, &sound);
    }
}
static void game_render(void *, double) {
}
static void game_input(void *self, const MoTechInputEvent *event) {
    const bool small = event->dx >= 0.0f && event->dx < 1e6f;
    const uint32_t moved = small ? (uint32_t)event->dx : 1u;
    ((Game *)self)->place += event->type == MOTECH_INPUT_MOTION ? moved : event->code;
}
static void game_view(void *self, const MoTechInputEvent *) {
    ((Game *)self)->views++;
}
static void game_reseed(void *self, uint64_t seed) {
    motech_shared_random_start(&((Game *)self)->shared, seed);
}
static void game_event(void *self, const MoTechTickEvent *event) {
    Game *g = self;
    CHECK_EQ(event->kind, (uint32_t)SOUND);
    g->sounds++;
    g->last_sound = event->tick;
    CHECK_EQ(g->host->emit(g->host, event), MOTECH_ERR_INVALID); /* no tick runs now */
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
    CHECK_EQ(motech_shared_random_state_part(&g->shared, &g->parts[0]), MOTECH_OK);
    g->parts[1] = (MoTechStatePart){.name = g->bad_state ? "engine" : "place",
                                    .self = &g->place,
                                    .max_bytes = sizeof(uint32_t),
                                    .save = place_save,
                                    .restore = place_restore,
                                    .hash = place_hash};
    *out = (MoTechStateSet){.parts = g->parts, .count = 2};
    return MOTECH_OK;
}

typedef struct Feed {
    MoTechInputEvent events[512];
    int count;
    int next;
} Feed;

static int feed_poll(void *self, MoTechInputEvent *out) {
    Feed *f = self;
    if (f->next >= f->count) {
        return 0;
    }
    *out = f->events[f->next++];
    return 1;
}

static uint64_t fixed_entropy(void *user) {
    return *(const uint64_t *)user;
}
static void last_line(void *user, int, const char *text) {
    test_format(user, 128, "%s", text);
}

typedef struct Rig {
    Game game;
    MoTechGameModApi mod;
    Feed feed;
    MoTechInputApi input;
    MoTechEngine *engine;
    char log[128];
} Rig;

static uint64_t g_rate = 64; /* the ticks in a second of the next engine */

static void rig_open(Rig *r, uint64_t entropy, int expected) {
    memset(r, 0, sizeof(*r));
    r->game.bad_state = expected != MOTECH_OK;
    const MoTechEngineConfig config = {.table = MOTECH_TABLE_HEADER(MoTechEngineConfig),
                                       .tick_rate = {g_rate, MOTECH_NS_PER_SECOND},
                                       .log = last_line,
                                       .log_user = r->log,
                                       .entropy = fixed_entropy,
                                       .entropy_user = &entropy};
    r->engine = motech_engine_create(&config);
    CHECK(r->engine != nullptr);
    r->mod = (MoTechGameModApi){.table = MOTECH_TABLE_HEADER(MoTechGameModApi),
                                .self = &r->game,
                                .init = game_init,
                                .shutdown = game_shutdown,
                                .tick = game_tick,
                                .render = game_render,
                                .on_input = game_input,
                                .reseed = game_reseed,
                                .on_view_input = game_view,
                                .state = game_state,
                                .on_event = game_event};
    r->input = (MoTechInputApi){.self = &r->feed, .poll = feed_poll};
    const MoTechPluginInfo infos[] = {{.table = MOTECH_TABLE_HEADER(MoTechPluginInfo),
                                       .kind = MOTECH_PLUGIN_GAMEMOD,
                                       .api_size = sizeof(r->mod),
                                       .name = "game",
                                       .api = &r->mod},
                                      {.table = MOTECH_TABLE_HEADER(MoTechPluginInfo),
                                       .kind = MOTECH_PLUGIN_INPUT,
                                       .api_size = sizeof(r->input),
                                       .name = "feed",
                                       .api = &r->input}};
    for (size_t i = 0; i < 2; i++) {
        CHECK_EQ(motech_engine_register_plugin(r->engine, &infos[i]), MOTECH_OK);
    }
    CHECK_EQ(motech_engine_boot(r->engine), expected);
}

static uint64_t hash_of(MoTechEngine *engine) {
    MoTechStateSet set;
    MoTechStateHash hash = {0};
    CHECK_EQ(motech_engine_state(engine, &set), MOTECH_OK);
    CHECK_EQ(motech_state_hash(&set, &hash), MOTECH_OK);
    return hash.total;
}

static size_t save_to(MoTechEngine *engine, uint8_t *block, size_t room) {
    MoTechStateSet set;
    size_t size = 0;
    CHECK_EQ(motech_engine_state(engine, &set), MOTECH_OK);
    CHECK_EQ(motech_state_save(&set, block, room, &size), MOTECH_OK);
    return size;
}

static int restore_from(MoTechEngine *engine, const uint8_t *block, size_t size) {
    MoTechStateSet set;
    CHECK_EQ(motech_engine_state(engine, &set), MOTECH_OK);
    return motech_state_restore(&set, block, size);
}

static void tape_tick(void *user, uint64_t tick, const MoTechTickEntry *inputs, size_t count) {
    Tape *tape = user;
    const bool fits = tick < LOG_TICKS && tape->total + count <= INPUTS_KEPT;
    CHECK(fits);
    if (!fits) {
        return;
    }
    memcpy(&tape->inputs[tape->total], inputs, count * sizeof(*inputs));
    tape->counts[tick] = count;
    tape->total += count;
}

static MoTechInputEvent key(uint32_t code, float value) {
    return (MoTechInputEvent){MOTECH_INPUT_BUTTON, MOTECH_DEVICE_KEYBOARD, code, value, 0, 0};
}

static uint8_t g_block[32768];
static constexpr double STEP = 1.0 / 64.0;

/* Keys, commands and cvars wait for the tick, and a replay of the tape gives the same state. */
static void test_inputs_and_replay(void) {
    static Rig live;
    static Rig again;
    static Tape tape;
    rig_open(&live, 5, MOTECH_OK);
    motech_engine_set_recorder(live.engine, tape_tick, &tape);
    MoTechConsole *con = motech_engine_console(live.engine);
    const uint64_t start = hash_of(live.engine);

    live.feed.events[0] = key(3, 1);
    live.feed.count = 1;
    CHECK_EQ(motech_engine_pump_input(live.engine), 1);
    CHECK_EQ(motech_console_exec(con, "jump \"two words\"; g_speed 4"), MOTECH_OK);
    CHECK_EQ(motech_console_exec(con, "g_speed"), MOTECH_OK);
    CHECK_EQ(live.game.views, 1); /* the picture saw the key at once */
    CHECK_EQ(live.game.speed->integer, 1);
    CHECK_EQ(hash_of(live.engine), start); /* the simulation saw nothing yet */
    CHECK_EQ(motech_engine_advance(live.engine, STEP), 1);
    CHECK_EQ(live.game.speed->integer, 4);
    CHECK_EQ(tape.counts[0], 3u);
    CHECK_EQ(motech_engine_reset_rng(live.engine), MOTECH_OK);
    CHECK_EQ(motech_console_exec(con, "toggle g_speed; jump"), MOTECH_OK);
    CHECK_EQ(motech_engine_advance(live.engine, STEP * 4.0), 4);
    CHECK_EQ(tape.counts[1], 3u);
    CHECK_EQ(tape.counts[2], 0u);

    /* a statement that is too long for a tick input is refused, never cut */
    char line[400] = "jump ";
    memset(line + 5, 'x', 300);
    CHECK_EQ(motech_console_exec(con, line), MOTECH_ERR_FULL);

    rig_open(&again, 5, MOTECH_OK);
    size_t at = 0;
    for (size_t tick = 0; tick < motech_engine_tick_count(live.engine); tick++) {
        CHECK_EQ(motech_engine_run_tick(again.engine, &tape.inputs[at], tape.counts[tick]),
                 MOTECH_OK);
        at += tape.counts[tick];
    }
    CHECK_EQ(hash_of(again.engine), hash_of(live.engine));
    CHECK_EQ(again.game.place, live.game.place);

    /* malformed inputs are refused before anything runs */
    MoTechTickEntry bad = {.kind = 0};
    CHECK_EQ(motech_engine_run_tick(again.engine, &bad, 1), MOTECH_ERR_INVALID);
    bad = (MoTechTickEntry){.kind = MOTECH_TICK_ENTRY_CVAR, .text = "g_speed"};
    CHECK_EQ(motech_engine_run_tick(again.engine, &bad, 1), MOTECH_ERR_INVALID);
    memset(bad.text, 'x', sizeof(bad.text));
    bad.kind = MOTECH_TICK_ENTRY_COMMAND;
    CHECK_EQ(motech_engine_run_tick(again.engine, &bad, 1), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_engine_run_tick(again.engine, nullptr, 1), MOTECH_ERR_INVALID);
    CHECK_EQ(hash_of(again.engine), hash_of(live.engine));
    motech_engine_destroy(live.engine);
    motech_engine_destroy(again.engine);
}

/* No tick runs while paused, and a step runs exactly one. */
static void test_pause(void) {
    static Rig r;
    rig_open(&r, 5, MOTECH_OK);
    CHECK_EQ(motech_engine_advance(r.engine, STEP * 1.5), 1);
    MoTechConsole *con = motech_engine_console(r.engine);
    CHECK_EQ(motech_console_exec(con, "pause"), MOTECH_OK);
    CHECK(motech_engine_paused(r.engine));
    CHECK_EQ(motech_engine_advance(r.engine, 100.0), 0);
    CHECK_EQ(r.game.ticks, 1);
    CHECK_NEAR(motech_engine_alpha(r.engine), 0.5, 1e-9);
    CHECK_EQ(motech_console_exec(con, "step"), MOTECH_OK);
    CHECK_EQ(motech_engine_step(r.engine), MOTECH_OK);
    CHECK_EQ(r.game.ticks, 3);
    CHECK_EQ(motech_engine_tick_count(r.engine), 3u);
    CHECK_NEAR(motech_engine_alpha(r.engine), 0.5, 1e-9);
    CHECK_EQ(motech_engine_advance(r.engine, STEP), 0);

    /* while paused the menus see every event, and only the last value of a key waits */
    const uint32_t place = r.game.place;
    for (int i = 0; i < 400; i++) {
        r.feed.events[i] = key(9, i % 2 == 0 ? 1.0f : 0.0f);
    }
    r.feed.events[400] =
        (MoTechInputEvent){MOTECH_INPUT_MOTION, MOTECH_DEVICE_MOUSE, 0, 0, 5.0f, 0};
    r.feed.count = 401;
    CHECK_EQ(motech_engine_pump_input(r.engine), 401);
    CHECK_EQ(r.game.views, 401);
    CHECK_EQ(r.game.place, place);
    CHECK_EQ(motech_console_exec(con, "pause 0"), MOTECH_OK);
    CHECK_EQ(motech_engine_advance(r.engine, STEP * 0.5), 1); /* no time was kept */
    motech_engine_destroy(r.engine);
    CHECK_EQ(motech_engine_step(nullptr), MOTECH_ERR_INVALID);
    CHECK(!motech_engine_paused(nullptr));
}

/* A fast mouse becomes one motion, and a full tick leaves the rest in the plugin. */
static void test_queue(void) {
    static Rig r;
    rig_open(&r, 5, MOTECH_OK);
    for (int i = 0; i < 500; i++) {
        r.feed.events[i] =
            (MoTechInputEvent){MOTECH_INPUT_MOTION, MOTECH_DEVICE_MOUSE, 0, 0, 1.0f, 0};
    }
    r.feed.count = 500;
    CHECK_EQ(motech_engine_pump_input(r.engine), 500);
    for (uint32_t i = 0; i < 500; i++) {
        r.feed.events[i] = key(1000 + i, 1);
    }
    r.feed.next = 0;
    CHECK_EQ(motech_engine_pump_input(r.engine), (int)MOTECH_TICK_ENTRIES_MAX - 1);
    CHECK_EQ(motech_console_exec(motech_engine_console(r.engine), "jump"), MOTECH_ERR_FULL);
    CHECK_EQ(motech_engine_advance(r.engine, STEP), 1);
    CHECK_EQ(motech_engine_pump_input(r.engine), 500 - ((int)MOTECH_TICK_ENTRIES_MAX - 1));
    motech_engine_destroy(r.engine);
}

/* A rollback runs a tick again and nobody hears its sound twice. */
static void test_events(void) {
    static Rig r;
    rig_open(&r, 5, MOTECH_OK);
    r.game.sends = true;
    const size_t size = save_to(r.engine, g_block, sizeof(g_block));
    for (int i = 0; i < 8; i++) {
        CHECK_EQ(motech_engine_run_tick(r.engine, nullptr, 0), MOTECH_OK);
    }
    CHECK_EQ(r.game.sounds, 8);
    CHECK_EQ(r.game.last_sound, 7u);
    CHECK_EQ(restore_from(r.engine, g_block, size), MOTECH_OK);
    for (int i = 0; i < 9; i++) {
        CHECK_EQ(motech_engine_run_tick(r.engine, nullptr, 0), MOTECH_OK);
    }
    CHECK_EQ(r.game.emitted, MOTECH_OK);
    CHECK_EQ(r.game.sounds, 9); /* only the tick that is new */
    CHECK_EQ(r.game.last_sound, 8u);

    /* a savestate that plays on is heard again */
    CHECK_EQ(restore_from(r.engine, g_block, size), MOTECH_OK);
    motech_engine_forget_events(r.engine);
    CHECK_EQ(motech_engine_run_tick(r.engine, nullptr, 0), MOTECH_OK);
    CHECK_EQ(r.game.sounds, 10);
    CHECK_EQ(r.game.last_sound, 0u);
    motech_engine_destroy(r.engine);
}

/* A tick that reads the host clock fails and is named. */
static void test_clock(void) {
    static Rig r;
    rig_open(&r, 5, MOTECH_OK);
    const MoTechHost *host = motech_engine_host(r.engine);
    CHECK(!isnan((float)host->clock(host)));
    CHECK_EQ(motech_engine_advance(r.engine, STEP), 1);
    r.game.reads_clock = true;
    CHECK_EQ(motech_engine_advance(r.engine, STEP), MOTECH_ERR_CONTRACT);
    CHECK_STR(motech_engine_contract_error(r.engine),
              "contract violated: tick 1: a tick read the host clock");
    CHECK_EQ(motech_engine_run_tick(r.engine, nullptr, 0), MOTECH_ERR_CONTRACT);
    r.game.reads_clock = false;
    CHECK_EQ(motech_engine_run_tick(r.engine, nullptr, 0), MOTECH_OK);
    motech_engine_destroy(r.engine);
}

/* The boot seed is shown, logged and saved, and another engine takes it over with the state. */
static void test_state(void) {
    static Rig first;
    static Rig second;
    rig_open(&first, 777, MOTECH_OK);
    rig_open(&second, 888, MOTECH_OK);
    CHECK_STR(first.log, "rng seed 777");
    MoTechCvarRegistry *cvars = motech_engine_cvars(first.engine);
    CHECK_STR(test_cvar(cvars, MOTECH_CVAR_ENGINE_BOOT_SEED)->string, "777");
    CHECK_EQ(motech_cvar_set(cvars, MOTECH_CVAR_ENGINE_BOOT_SEED, "1"), MOTECH_ERR_READONLY);
    CHECK(hash_of(first.engine) != hash_of(second.engine));
    CHECK_EQ(motech_cvar_set(cvars, "g_speed", "6"), MOTECH_OK);
    CHECK_EQ(motech_engine_advance(first.engine, STEP * 3.0), 3);

    const size_t size = save_to(first.engine, g_block, sizeof(g_block));
    CHECK_EQ(restore_from(second.engine, g_block, size), MOTECH_OK);
    CHECK_EQ(motech_engine_rng_seed(second.engine), 777u);
    CHECK_EQ(motech_engine_tick_count(second.engine), 3u);
    CHECK_EQ(second.game.speed->integer, 6);
    CHECK_EQ(hash_of(first.engine), hash_of(second.engine));
    CHECK_EQ(motech_engine_run_tick(first.engine, nullptr, 0), MOTECH_OK);
    CHECK_EQ(motech_engine_run_tick(second.engine, nullptr, 0), MOTECH_OK);
    CHECK_EQ(hash_of(first.engine), hash_of(second.engine));

    /* the seed that the log shows replays the run */
    static Rig pinned;
    rig_open(&pinned, 1, MOTECH_OK);
    motech_engine_destroy(second.engine);
    rig_open(&second, 777, MOTECH_OK);
    const MoTechTickEntry pin = {.kind = MOTECH_TICK_ENTRY_CVAR, .text = "g_rngSeed 777"};
    CHECK_EQ(motech_engine_run_tick(pinned.engine, &pin, 1), MOTECH_OK);
    CHECK_EQ(motech_engine_run_tick(second.engine, nullptr, 0), MOTECH_OK);
    CHECK_EQ(hash_of(pinned.engine), hash_of(second.engine));

    /* an engine with another list of simulation cvars refuses the state */
    CHECK(motech_cvar_register(motech_engine_cvars(pinned.engine), "g_more", "1",
                               MOTECH_CVAR_SIMULATION) != nullptr);
    CHECK_EQ(restore_from(pinned.engine, g_block, size), MOTECH_ERR_FORMAT);
    motech_engine_destroy(first.engine);
    motech_engine_destroy(second.engine);
    motech_engine_destroy(pinned.engine);

    /* a part that takes a name twice never boots */
    static Rig bad;
    rig_open(&bad, 1, MOTECH_ERR_CONTRACT);
    MoTechStateSet set;
    CHECK_EQ(motech_engine_state(bad.engine, &set), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_engine_run_tick(bad.engine, nullptr, 0), MOTECH_ERR_INVALID);
    motech_engine_destroy(bad.engine);
}

/* A save, a restore and a second run agree at a fast and at a slow tick rate. */
static void test_rates(void) {
    static const uint64_t rates[] = {984, 37};
    static Rig r;
    for (size_t i = 0; i < 2; i++) {
        g_rate = rates[i];
        rig_open(&r, 5, MOTECH_OK);
        r.game.sends = true;
        const double frame = 4.0 / (double)g_rate;
        for (int n = 0; n < 5; n++) {
            CHECK_EQ(motech_engine_advance(r.engine, frame), 4);
        }
        const size_t size = save_to(r.engine, g_block, sizeof(g_block));
        for (int n = 0; n < 5; n++) {
            CHECK_EQ(motech_engine_advance(r.engine, frame), 4);
        }
        const uint64_t end = hash_of(r.engine);
        CHECK_EQ(restore_from(r.engine, g_block, size), MOTECH_OK);
        CHECK_EQ(motech_engine_tick_count(r.engine), 20u);
        for (int n = 0; n < 20; n++) {
            CHECK_EQ(motech_engine_run_tick(r.engine, nullptr, 0), MOTECH_OK);
        }
        CHECK_EQ(hash_of(r.engine), end);
        CHECK_EQ(r.game.sounds, 40);
        motech_engine_destroy(r.engine);
    }
    g_rate = 64;
}

/* A number that is not finite never reaches a tick, and a motion sum never becomes infinite. */
static void test_hostile_events(void) {
    static Rig r;
    static Tape tape;
    rig_open(&r, 5, MOTECH_OK);
    motech_engine_set_recorder(r.engine, tape_tick, &tape);
    const MoTechInputEvent motion = {MOTECH_INPUT_MOTION, MOTECH_DEVICE_MOUSE, 0, 0, 3e38f, 0};
    r.feed.events[0] = key(3, NAN);
    r.feed.events[1] = motion;
    r.feed.events[1].dx = INFINITY;
    r.feed.events[2] = motion;
    r.feed.events[2].dy = NAN;
    r.feed.events[3] = motion;
    r.feed.events[4] = motion;
    r.feed.count = 5;
    CHECK_EQ(motech_engine_pump_input(r.engine), 5);
    CHECK_EQ(motech_engine_advance(r.engine, STEP), 1);
    CHECK_EQ(tape.counts[0], 2u);
    CHECK_EQ(tape.inputs[0].event.dx, 3e38f);
    CHECK_EQ(tape.inputs[1].event.dx, 3e38f);

    const uint64_t before = hash_of(r.engine);
    MoTechTickEntry bad = {.kind = MOTECH_TICK_ENTRY_EVENT, .event = key(3, -INFINITY)};
    CHECK_EQ(motech_engine_run_tick(r.engine, &bad, 1), MOTECH_ERR_INVALID);
    bad.event = motion;
    bad.event.dy = NAN;
    CHECK_EQ(motech_engine_run_tick(r.engine, &bad, 1), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_engine_run_tick(r.engine, &bad, MOTECH_TICK_ENTRIES_MAX + 1),
             MOTECH_ERR_INVALID);
    CHECK_EQ(hash_of(r.engine), before);

    r.game.sends_last = true;
    CHECK_EQ(motech_engine_run_tick(r.engine, nullptr, 0), MOTECH_OK);
    CHECK_EQ(r.game.emitted, MOTECH_ERR_INVALID);
    CHECK_EQ(r.game.sounds, 0);
    motech_engine_destroy(r.engine);
}

/* A saved engine part that names one cvar twice and leaves another out is refused. */
static void test_repeated_cvar(void) {
    static Rig r;
    rig_open(&r, 5, MOTECH_OK);
    MoTechCvarRegistry *cvars = motech_engine_cvars(r.engine);
    CHECK(motech_cvar_register(cvars, "g_aa", "1", MOTECH_CVAR_SIMULATION) != nullptr);
    CHECK(motech_cvar_register(cvars, "g_bb", "1", MOTECH_CVAR_SIMULATION) != nullptr);
    const size_t size = save_to(r.engine, g_block, sizeof(g_block));
    bool renamed = false;
    for (size_t at = 0; at + 5 <= size && !renamed; at++) {
        if (memcmp(g_block + at, "g_bb", 5) == 0) {
            memcpy(g_block + at, "G_AA", 5);
            renamed = true;
        }
    }
    CHECK(renamed);
    CHECK_EQ(restore_from(r.engine, g_block, size), MOTECH_ERR_FORMAT);
    motech_engine_destroy(r.engine);
}

/* A saved cvar text that ends before its length is corrupt, never a shorter value. */
static void test_cut_cvar_value(void) {
    static Rig r;
    rig_open(&r, 5, MOTECH_OK);
    MoTechCvarRegistry *cvars = motech_engine_cvars(r.engine);
    CHECK(motech_cvar_register(cvars, "g_aa", "100", MOTECH_CVAR_SIMULATION) != nullptr);
    const size_t size = save_to(r.engine, g_block, sizeof(g_block));
    CHECK_EQ(motech_cvar_set_force(cvars, "g_aa", "5"), MOTECH_OK);
    CHECK_EQ(motech_engine_step(r.engine), MOTECH_OK);
    const uint64_t before = hash_of(r.engine);
    bool cut = false;
    for (size_t at = 0; at + 9 <= size && !cut; at++) {
        if (memcmp(g_block + at, "g_aa\000100", 9) == 0) {
            g_block[at + 6] = 0; /* the value "100" now ends after its first digit */
            cut = true;
        }
    }
    CHECK(cut);
    CHECK_EQ(restore_from(r.engine, g_block, size), MOTECH_ERR_FORMAT);
    CHECK_STR(test_cvar(cvars, "g_aa")->string, "5");
    CHECK_EQ(hash_of(r.engine), before);
    motech_engine_destroy(r.engine);
}

/* A tick number holds 64 events and one tick run holds 256 new events. */
static void test_event_limits(void) {
    static Rig r;
    rig_open(&r, 5, MOTECH_OK);
    r.game.burst = 1;
    CHECK_EQ(motech_engine_run_tick(r.engine, nullptr, 0), MOTECH_OK);
    CHECK_EQ(r.game.emitted, MOTECH_ERR_FULL);
    CHECK_EQ(r.game.sounds, (int)MOTECH_TICK_EVENTS_MAX);
    motech_engine_forget_events(r.engine);
    r.game.burst = 4;
    CHECK_EQ(motech_engine_run_tick(r.engine, nullptr, 0), MOTECH_OK);
    CHECK_EQ(r.game.emitted, MOTECH_ERR_FULL);
    CHECK_EQ(r.game.sounds, 5 * (int)MOTECH_TICK_EVENTS_MAX);
    motech_engine_destroy(r.engine);
}

/* Null engines, huge counts and unknown kinds are refused before a tick runs. */
static void test_null_and_huge(void) {
    MoTechStateSet set;
    const MoTechTickEntry none = {.kind = MOTECH_TICK_ENTRY_COMMAND};
    CHECK_EQ(motech_engine_run_tick(nullptr, &none, 1), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_engine_state(nullptr, &set), MOTECH_ERR_INVALID);
    motech_engine_set_recorder(nullptr, tape_tick, nullptr);
    motech_engine_set_paused(nullptr, true);
    motech_engine_forget_events(nullptr);

    static Rig r;
    rig_open(&r, 5, MOTECH_OK);
    CHECK_EQ(motech_engine_state(r.engine, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_engine_run_tick(r.engine, &none, SIZE_MAX), MOTECH_ERR_INVALID);
    MoTechTickEntry bad = {.kind = MOTECH_TICK_ENTRY_CVAR + 1};
    CHECK_EQ(motech_engine_run_tick(r.engine, &bad, 1), MOTECH_ERR_INVALID);
    bad.kind = UINT32_MAX;
    CHECK_EQ(motech_engine_run_tick(r.engine, &bad, 1), MOTECH_ERR_INVALID);
    bad = (MoTechTickEntry){.kind = MOTECH_TICK_ENTRY_CVAR, .text = " 1"};
    CHECK_EQ(motech_engine_run_tick(r.engine, &bad, 1), MOTECH_ERR_INVALID);
    bad = (MoTechTickEntry){.kind = MOTECH_TICK_ENTRY_CVAR, .text = "g_missing 1"};
    CHECK(motech_engine_run_tick(r.engine, &bad, 1) != MOTECH_OK);
    CHECK_EQ(motech_engine_tick_count(r.engine), 0u);
    CHECK_EQ(r.game.ticks, 0);
    motech_engine_shutdown(r.engine);
    CHECK_EQ(motech_engine_step(r.engine), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_engine_run_tick(r.engine, nullptr, 0), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_engine_state(r.engine, &set), MOTECH_ERR_INVALID);
    motech_engine_destroy(r.engine);
}

/* The last tick number names no tick, so an engine restored to it runs none and never wraps. */
static void test_last_tick(void) {
    static Rig r;
    rig_open(&r, 5, MOTECH_OK);
    const size_t size = save_to(r.engine, g_block, sizeof(g_block));
    /* the engine part comes first, behind the header and the rows of the three parts */
    uint8_t *ticks = g_block + 32 + (size_t)3 * (MOTECH_STATE_NAME_BYTES + 8);
    motech_state_put_u64(ticks, UINT64_MAX - 1);
    CHECK_EQ(restore_from(r.engine, g_block, size), MOTECH_OK);
    CHECK_EQ(motech_engine_run_tick(r.engine, nullptr, 0), MOTECH_OK);
    CHECK_EQ(motech_engine_run_tick(r.engine, nullptr, 0), MOTECH_ERR_FULL);
    CHECK_EQ(motech_engine_advance(r.engine, STEP), MOTECH_ERR_FULL);
    CHECK_EQ(motech_engine_tick_count(r.engine), UINT64_MAX);
    CHECK_EQ(r.game.ticks, 1);
    motech_engine_destroy(r.engine);
}

int main(void) {
    test_begin();
    test_last_tick();
    test_inputs_and_replay();
    test_pause();
    test_queue();
    test_events();
    test_clock();
    test_state();
    test_rates();
    test_hostile_events();
    test_repeated_cvar();
    test_cut_cvar_value();
    test_event_limits();
    test_null_and_huge();
    return test_finish();
}
