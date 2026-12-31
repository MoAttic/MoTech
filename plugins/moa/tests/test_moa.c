#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "internal.h"
#include "motech/json.h"
#include "motech/text.h"

/*
 * A GameMod runs a small level in a real engine: a trigger zone, a lift, an elevator that hums, two
 * carried things that fire and a probe of the physics and the controls. tests/level/level.json says
 * what stands in the level, what the game answers and what happens. One of the two carried things
 * gets a bad press and faults. The hash at the end is the same on every processor.
 */

extern const MoaFile level_files[];

constexpr uint64_t LEVEL_HASH = 0x2a870da5b0e79d81;
constexpr uint32_t TICKS = 160;
constexpr uint32_t MIDDLE = 80;
constexpr uint32_t GUESSED = 6; /* the wrong ticks before a rollback */
constexpr uint32_t GUESS_EVERY = 7;
constexpr uint64_t SEED = 77;
constexpr size_t SAVE_BYTES = 65536;

enum {
    PLAYER = 1,
    ZONE = 2,
    LIFT = 3,
    PROBE = 6,
    EXTRA = 7,
    ELEVATOR = 8,
    ENTITIES = 9,
    LEG_TICKS = 16, /* the elevator waits one second and moves one second */
    NODES = 1024,
    FORM_MAX = 12,
    ANSWER_BYTES = 64,
    ROWS_MAX = 16,
    LINE_BYTES = 400,
    KEY_JUMP = 1,
    KEY_WRECK = 2, /* a wrong guess: it changes which instances there are */
    KEY_TURN = 3,
    SOUND = 1,
    FLASH = 2,
    MAX_EVENTS = 4
};

static int g_failures;

#define CHECK(cond)                                                                                \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            (void)fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond);         \
            g_failures++;                                                                          \
        }                                                                                          \
    } while (0)

/* The document of the level. */
static MoTechJsonNode g_nodes[NODES];
static MoTechJson g_json;

/* The one body of the level. The plugin knows a world by its pointer alone. */
struct MoTechPhysicsWorld {
    float height;
    float speed;
};

/* What the level remembers between two ticks. Every member has 4 bytes, so there is no padding. */
typedef struct Memory {
    int32_t pool[ENTITIES];
    uint32_t counted[ENTITIES];
    uint32_t trips[ENTITIES];
    uint32_t arrives[ENTITIES];
    float height[ENTITIES];
    float light;
    struct MoTechPhysicsWorld world;
} Memory;

typedef struct Level Level;

/* A function of a play module. */
typedef struct Row {
    Level *level;
    bool pool;
    char does[FORM_MAX];
    char form[FORM_MAX];
    uint8_t bytes[ANSWER_BYTES];
    size_t size;
} Row;

struct Level {
    const MoTechHost *host;
    MoTechMoa *moa;
    Memory memory;
    MoTechSharedRandom random;
    MoTechInputMap *controls;
    MoTechPhysicsApi physics_api;
    MoTechPhysicsState physics;
    MoTechStatePart parts[4];
    Row rows[ROWS_MAX];
    uint32_t row_count;
    bool flood; /* a signal goes out until the plugin refuses it */
    uint32_t flooded;
    uint32_t heard[3]; /* by the kind of the event */
    uint32_t faults;
    uint32_t refused_cues;
    uint32_t refused_loops;
    uint32_t max_loops;
    char fault[LINE_BYTES];
};

/* ---- the document ---- */

static const MoaFile *file_named(const char *name) {
    const MoaFile *file = level_files;
    while (file->name != nullptr && strcmp(file->name, name) != 0) {
        file++;
    }
    CHECK(file->name != nullptr);
    return file;
}

static uint32_t member(uint32_t object, const char *name) {
    const uint32_t node = motech_json_member(&g_json, object, name);
    CHECK(node != MOTECH_JSON_NONE);
    return node;
}

static double number(uint32_t node) {
    double value = 0;
    CHECK(motech_json_number(&g_json, node, &value));
    return value;
}

static uint32_t number_of(uint32_t object, const char *name) {
    const double value = number(member(object, name));
    return (uint32_t)value;
}

static void text_of(uint32_t object, const char *name, char *out, size_t cap) {
    CHECK(motech_json_text(&g_json, member(object, name), out, cap));
}

/* Lays values out as the C struct with those members: b and B take one byte, the others four. */
static size_t lay_values(uint32_t object, uint8_t *out) {
    char form[FORM_MAX];
    text_of(object, "form", form, sizeof form);
    const uint32_t values = member(object, "values");
    size_t at = 0;
    for (uint32_t i = 0; form[i] != 0; i++) {
        const double value = number(motech_json_item(&g_json, values, i));
        const float real = (float)value;
        const uint32_t whole = (uint32_t)value;
        if (form[i] == 'b' || form[i] == 'B') {
            out[at++] = (uint8_t)whole;
            continue;
        }
        at = (at + 3) / 4 * 4;
        memcpy(out + at, form[i] == 'f' ? (const void *)&real : (const void *)&whole, 4);
        at += 4;
    }
    return at;
}

static void read_args(uint32_t object, MoTechMoaEvent *event) {
    char form[FORM_MAX];
    text_of(object, "form", form, sizeof form);
    const uint32_t values = member(object, "values");
    for (; form[event->count] != 0; event->count++) {
        const double value = number(motech_json_item(&g_json, values, event->count));
        MoaValue *arg = &event->args[event->count];
        switch (form[event->count]) {
        case 'e':
            *arg = moa_entity((MoaEntity)value);
            break;
        case 'b':
            *arg = moa_bool(value != 0);
            break;
        default:
            *arg = moa_u32((uint32_t)value);
            break;
        }
    }
}

static MoTechMoaEvent event_of(const Level *level, uint32_t object) {
    char module[MOTECH_MOA_NAME_BYTES];
    char name[MOTECH_MOA_NAME_BYTES];
    text_of(object, "module", module, sizeof module);
    text_of(object, "event", name, sizeof name);
    const MoTechMoaEvent event = {.event = motech_moa_event(level->moa, module, name)};
    CHECK(event.event >= 0);
    return event;
}

/* ---- the scene ---- */

static bool alive(void *self, MoaEntity entity) {
    (void)self;
    return entity >= PLAYER && entity < ENTITIES;
}

static bool is_player(void *self, MoaEntity entity) {
    (void)self;
    return entity == PLAYER;
}

static bool may_act(void *self, MoaEntity actor, MoaEntity thing) {
    (void)self;
    return actor == PLAYER && thing != PLAYER;
}

static uint32_t now(const Level *level) {
    return (uint32_t)level->host->tick(level->host);
}

static bool at_goal(void *self, MoaEntity entity) {
    const Level *level = self;
    return now(level) >= level->memory.arrives[entity];
}

static void travel(void *self, MoaEntity entity, const MoTechMoaTravel *way) {
    Level *level = self;
    const double hz = motech_tick_rate_hz(level->host->tick_rate(level->host));
    level->memory.height[entity] = way->rise_m;
    level->memory.arrives[entity] = now(level) + (uint32_t)((double)way->seconds * hz);
    level->memory.trips[entity]++;
}

static void show(void *self, MoaEntity entity, bool shown) {
    (void)self;
    (void)entity;
    (void)shown;
}

static MoTechVec3 place(void *self, MoaEntity entity) {
    const Level *level = self;
    return motech_vec3((float)entity, level->memory.height[entity], 0);
}

static float light_level(void *self, MoaEntity entity, uint32_t group) {
    (void)entity;
    (void)group;
    return ((const Level *)self)->memory.light;
}

static void set_light(void *self, uint32_t group, float level) {
    CHECK(group == 2);
    ((Level *)self)->memory.light = level;
}

/* The game knows every cue but one. */
static bool find_cue(void *self, uint32_t kind, const char *cue, uint32_t *value) {
    (void)self;
    CHECK(kind == SOUND || kind == FLASH);
    *value = (uint32_t)motech_state_mix(MOTECH_STATE_HASH_START, cue, strlen(cue));
    return strcmp(cue, "lift_stop") != 0;
}

static bool find_body(void *self, MoaEntity entity, MoTechBodyId *body) {
    (void)self;
    *body = (MoTechBodyId)entity;
    return entity == PROBE;
}

static int body_state(MoTechPhysicsWorld *world, MoTechBodyId body, MoTechBodyState *out) {
    *out = (MoTechBodyState){.position = {0, world->height, 0}, .velocity = {0, world->speed, 0}};
    return body == PROBE ? MOTECH_OK : MOTECH_ERR_NOT_FOUND;
}

static int body_impulse(MoTechPhysicsWorld *world, MoTechBodyId body, MoTechVec3 impulse,
                        const MoTechVec3 *point) {
    CHECK(body == PROBE && point == nullptr);
    world->speed += impulse.y;
    return MOTECH_OK;
}

static const MoTechInputMap *find_controls(void *self, MoaEntity entity) {
    return entity == PROBE ? ((const Level *)self)->controls : nullptr;
}

/* ---- the play modules ---- */

static bool answer(void *user, const MoaValue *args, size_t count, MoaValue *result, void *bytes) {
    const Row *row = user;
    CHECK(count >= 1);
    if (row->pool) {
        result->as.integer = row->level->memory.pool[args[0].as.entity];
    } else if (result->kind == MOA_STRUCT) {
        CHECK(result->size == row->size);
        memcpy(bytes, row->bytes, row->size);
    } else {
        uint32_t whole = 0;
        memcpy(&whole, row->bytes, sizeof whole);
        result->as.natural = whole;
    }
    return true;
}

/* A command that causes an event sends it at once, and the plugin keeps it. */
static void send_link(Level *level, MoaEntity actor) {
    const uint32_t link = member(0, "link");
    const MoaEntity to = number_of(link, "entity");
    MoTechMoaEvent event = event_of(level, link);
    event.count = 1;
    event.args[0] = moa_entity(actor);
    MoaValue before = {};
    MoaValue after = {};
    const MoTechMoaField phase = {to, "Lift", "phase"};
    /* a wrong guess may have taken the lift away */
    const int there = motech_moa_field(level->moa, &phase, &before);
    int rc = motech_moa_send(level->moa, to, &event);
    CHECK(rc == MOTECH_OK);
    while (level->flood && rc == MOTECH_OK) {
        level->flooded++;
        rc = motech_moa_send(level->moa, to, &event);
        CHECK(rc == MOTECH_OK || rc == MOTECH_ERR_FULL);
    }
    CHECK(motech_moa_field(level->moa, &phase, &after) == there);
    CHECK(before.as.integer == after.as.integer);
    /* nothing can be saved, restored or digested halfway through a handler */
    uint64_t hash = 0;
    CHECK(level->parts[0].hash(level->moa, &hash) == MOTECH_ERR_CONTRACT);
}

static void effect(void *user, const MoaValue *args, size_t count) {
    const Row *row = user;
    Level *level = row->level;
    const MoaEntity entity = args[0].as.entity;
    if (strcmp(row->does, "link") == 0) {
        send_link(level, args[1].as.entity);
    } else if (strcmp(row->does, "spend") == 0) {
        level->memory.pool[entity] -= (int32_t)args[count - 1].as.integer;
    } else {
        level->memory.counted[entity]++;
    }
}

/* Binds every function that a list of the document names. */
static void bind_rows(Level *level, const char *list, bool queries) {
    const uint32_t rows = member(0, list);
    for (uint32_t i = 0; i < motech_json_count(&g_json, rows); i++) {
        const uint32_t node = motech_json_item(&g_json, rows, i);
        char module[MOTECH_MOA_NAME_BYTES];
        char name[MOTECH_MOA_NAME_BYTES];
        text_of(node, "module", module, sizeof module);
        text_of(node, "name", name, sizeof name);
        CHECK(level->row_count < ROWS_MAX);
        Row *row = &level->rows[level->row_count++];
        row->level = level;
        int rc = MOTECH_OK;
        if (queries) {
            text_of(node, "form", row->form, sizeof row->form);
            row->pool = strcmp(row->form, "pool") == 0;
            row->size = row->pool ? 0 : lay_values(node, row->bytes);
            rc = motech_moa_bind_query(level->moa, module, name, answer, row);
        } else {
            text_of(node, "does", row->does, sizeof row->does);
            rc = motech_moa_bind_command(level->moa, module, name, effect, row);
        }
        CHECK(rc == MOTECH_OK);
    }
}

/* ---- the GameMod ---- */

static const char *const GRANTS[] = {"engine::entity@1", "engine::light@1",   "engine::random@1",
                                     "engine::sound@1",  "engine::physics@1", "engine::input@1",
                                     "play::damage@1",   "play::mechanism@1"};

static MoTechMoaConfig config_of(Level *level) {
    const MoaFile *table = file_named("moa.capabilities.json");
    return (MoTechMoaConfig){
        .table = MOTECH_TABLE_HEADER(MoTechMoaConfig),
        .host = level->host,
        .capabilities = (const char *)table->bytes,
        .capabilities_bytes = table->size,
        .limits = {.memory_pages = 1,
                   .state_bytes = 128,
                   .stack_bytes = 1024,
                   .commands_per_event = 8,
                   .fuel_per_event = 500,
                   .steps_per_event = 20000},
        .max_instances = ENTITIES,
        .max_events = MAX_EVENTS,
        .max_loops = level->max_loops,
        .scene = {.self = level,
                  .alive = alive,
                  .is_player = is_player,
                  .may_act = may_act,
                  .at_goal = at_goal,
                  .travel = travel,
                  .show = show,
                  .place = place,
                  .light_level = light_level,
                  .set_light = set_light,
                  .random = &level->random},
        .cues = {.self = level, .find = find_cue, .sound_kind = SOUND, .light_kind = FLASH},
        .bodies = {.self = level, .find = find_body, .physics = &level->physics},
        .controls = {.self = level, .find = find_controls}};
}

/* Loads a module with the grants of this level and that of the module `more`. */
static int load(MoTechMoa *moa, const char *name, const char *more) {
    char path[MOTECH_MOA_NAME_BYTES];
    CHECK(motech_text_format(path, sizeof path, "%s.wasm", name) == MOTECH_OK);
    const MoaFile *file = file_named(path);
    const char *grants[sizeof GRANTS / sizeof *GRANTS + 1];
    memcpy(grants, GRANTS, sizeof GRANTS);
    grants[sizeof GRANTS / sizeof *GRANTS] = more;
    const MoTechMoaSource source = {.name = name,
                                    .wasm = file->bytes,
                                    .size = file->size,
                                    .grants = grants,
                                    .grant_count = sizeof grants / sizeof *grants};
    return motech_moa_load(moa, &source);
}

static void load_all(Level *level) {
    char carried[MOTECH_MOA_NAME_BYTES];
    text_of(motech_json_item(&g_json, member(0, "sent"), 0), "module", carried, sizeof carried);
    const uint32_t placed = member(0, "placed");
    for (uint32_t i = 0; i < motech_json_count(&g_json, placed); i++) {
        char module[MOTECH_MOA_NAME_BYTES];
        text_of(motech_json_item(&g_json, placed, i), "module", module, sizeof module);
        const int rc = load(level->moa, module, carried);
        CHECK(rc == MOTECH_OK || rc == MOTECH_ERR_EXISTS);
    }
}

static void attach_all(Level *level) {
    const uint32_t placed = member(0, "placed");
    for (uint32_t i = 0; i < motech_json_count(&g_json, placed); i++) {
        const uint32_t node = motech_json_item(&g_json, placed, i);
        char module[MOTECH_MOA_NAME_BYTES];
        char behavior[MOTECH_MOA_NAME_BYTES];
        text_of(node, "module", module, sizeof module);
        text_of(node, "behavior", behavior, sizeof behavior);
        const MoaEntity entity = number_of(node, "entity");
        CHECK(motech_moa_attach(level->moa, module, behavior, entity) == MOTECH_OK);
    }
}

static int save_memory(void *self, void *bytes, size_t capacity, size_t *size) {
    if (capacity < sizeof(Memory)) {
        return MOTECH_ERR_FULL;
    }
    memcpy(bytes, self, sizeof(Memory));
    *size = sizeof(Memory);
    return MOTECH_OK;
}

static int restore_memory(void *self, const void *bytes, size_t size) {
    if (size != sizeof(Memory)) {
        return MOTECH_ERR_FORMAT;
    }
    memcpy(self, bytes, size);
    return MOTECH_OK;
}

static int hash_memory(void *self, uint64_t *out) {
    *out = motech_state_mix(MOTECH_STATE_HASH_START, self, sizeof(Memory));
    return MOTECH_OK;
}

static int init(void *self, const MoTechHost *host) {
    Level *level = self;
    level->host = host;
    level->physics_api.body_state = body_state;
    level->physics_api.body_impulse = body_impulse;
    level->physics =
        (MoTechPhysicsState){.api = &level->physics_api, .world = &level->memory.world};
    level->memory.world.height = 1.5f;
    for (int i = 0; i < ENTITIES; i++) {
        level->memory.pool[i] = 6;
    }
    level->controls = motech_input_create();
    if (level->controls == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    const int jump = motech_input_define_action(level->controls, "jump");
    const int turn = motech_input_define_axis(level->controls, "turn", 1);
    const MoTechInputSource key = {MOTECH_DEVICE_KEYBOARD, MOTECH_INPUT_BUTTON, KEY_JUMP};
    const MoTechInputSource stick = {MOTECH_DEVICE_GAMEPAD, MOTECH_INPUT_AXIS, KEY_TURN};
    CHECK(motech_input_bind_action(level->controls, jump, key) == MOTECH_OK);
    CHECK(motech_input_bind_axis(level->controls, turn, stick, 1, 0) == MOTECH_OK);
    const MoTechMoaConfig config = config_of(level);
    const int rc = motech_moa_create(&config, &level->moa);
    if (rc != MOTECH_OK) {
        return rc;
    }
    bind_rows(level, "answers", true);
    bind_rows(level, "effects", false);
    load_all(level);
    CHECK(motech_moa_state_part(level->moa, &level->parts[0]) == MOTECH_OK);
    attach_all(level);
    return MOTECH_OK;
}

static void shutdown(void *self) {
    Level *level = self;
    motech_moa_destroy(level->moa);
    motech_input_destroy(level->controls);
}

/* A wrong guess of the player: the lift goes, and another one comes with other numbers. */
static void wreck(Level *level) {
    (void)motech_moa_detach(level->moa, LIFT);
    (void)motech_moa_attach(level->moa, "lift", "Lift", EXTRA);
    (void)motech_moa_detach(level->moa, ELEVATOR);
    (void)motech_moa_detach(level->moa, PROBE);
    (void)motech_moa_attach(level->moa, "probe", "Probe", PROBE);
}

static void on_input(void *self, const MoTechInputEvent *event) {
    Level *level = self;
    if (event->code == KEY_WRECK) {
        wreck(level);
    } else {
        motech_input_handle_event(level->controls, event);
    }
}

static void tick(void *self, double fixed_dt) {
    (void)fixed_dt;
    Level *level = self;
    motech_shared_random_advance(&level->random);
    const uint32_t sent = member(0, "sent");
    for (uint32_t i = 0; i < motech_json_count(&g_json, sent); i++) {
        const uint32_t node = motech_json_item(&g_json, sent, i);
        if (number_of(node, "tick") == now(level)) {
            MoTechMoaEvent event = event_of(level, node);
            read_args(node, &event);
            const MoaEntity entity = number_of(node, "entity");
            CHECK(motech_moa_send(level->moa, entity, &event) == MOTECH_OK);
        }
    }
    CHECK(motech_moa_tick(level->moa) == MOTECH_OK);
    motech_input_begin_frame(level->controls);
}

static void render(void *self, double alpha) {
    (void)self;
    (void)alpha;
}

static void reseed(void *self, uint64_t seed) {
    motech_shared_random_start(&((Level *)self)->random, seed);
}

static int state(void *self, MoTechStateSet *out) {
    Level *level = self;
    level->parts[1] = (MoTechStatePart){.name = "level",
                                        .self = &level->memory,
                                        .max_bytes = sizeof level->memory,
                                        .save = save_memory,
                                        .restore = restore_memory,
                                        .hash = hash_memory};
    int rc = motech_shared_random_state_part(&level->random, &level->parts[2]);
    if (rc == MOTECH_OK) {
        rc = motech_input_state_part(level->controls, &level->parts[3]);
    }
    *out = (MoTechStateSet){.parts = level->parts, .count = 4};
    return rc;
}

static void on_event(void *self, const MoTechTickEvent *event) {
    Level *level = self;
    CHECK(event->kind == SOUND || event->kind == FLASH);
    CHECK(event->position.x == (float)event->entity);
    level->heard[event->kind]++;
}

static void take_log(void *user, int severity, const char *message) {
    Level *level = user;
    if (strncmp(message, "moa: fault", strlen("moa: fault")) == 0) {
        CHECK(severity == MOTECH_LOG_ERROR);
        level->faults++;
        motech_text_message(level->fault, sizeof level->fault, "%s", message);
    }
    level->refused_cues += strcmp(message, "moa: the cue \"lift_stop\" is unknown") == 0 ? 1 : 0;
    static const char PAST[] = "moa: the cue \"lift_move\" does not repeat past max_loops";
    level->refused_loops += strcmp(message, PAST) == 0 ? 1 : 0;
}

/* ---- the runs ---- */

/* One game: the level, its table and the engine around it. */
typedef struct Game {
    Level level;
    MoTechGameModApi mod;
    MoTechEngine *engine;
    MoTechStateSet set;
} Game;

static Game *open_game_of(MoTechTickRate rate, bool flood, uint32_t max_loops) {
    Game *game = calloc(1, sizeof *game);
    if (game == nullptr) {
        exit(EXIT_FAILURE);
    }
    game->level.flood = flood;
    game->level.max_loops = max_loops;
    game->mod = (MoTechGameModApi){.table = MOTECH_TABLE_HEADER(MoTechGameModApi),
                                   .self = &game->level,
                                   .init = init,
                                   .shutdown = shutdown,
                                   .tick = tick,
                                   .render = render,
                                   .on_input = on_input,
                                   .reseed = reseed,
                                   .state = state,
                                   .on_event = on_event};
    const MoTechEngineConfig config = {.table = MOTECH_TABLE_HEADER(MoTechEngineConfig),
                                       .tick_rate = rate,
                                       .log = take_log,
                                       .log_user = &game->level};
    game->engine = motech_engine_create(&config);
    const MoTechPluginInfo info = {.table = MOTECH_TABLE_HEADER(MoTechPluginInfo),
                                   .kind = MOTECH_PLUGIN_GAMEMOD,
                                   .api_size = sizeof game->mod,
                                   .name = "level",
                                   .api = &game->mod};
    if (game->engine == nullptr ||
        motech_engine_register_plugin(game->engine, &info) != MOTECH_OK) {
        exit(EXIT_FAILURE);
    }
    char seed[LINE_BYTES];
    CHECK(motech_text_format(seed, sizeof seed, "%" PRIu64, SEED) == MOTECH_OK);
    CHECK(motech_cvar_set(motech_engine_cvars(game->engine), "g_rngSeed", seed) == MOTECH_OK);
    if (motech_engine_boot(game->engine) != MOTECH_OK) {
        (void)fprintf(stderr, "boot: %s\n", motech_engine_contract_error(game->engine));
        exit(EXIT_FAILURE);
    }
    CHECK(motech_engine_state(game->engine, &game->set) == MOTECH_OK);
    return game;
}

static Game *open_game(MoTechTickRate rate, bool flood) {
    return open_game_of(rate, flood, ENTITIES);
}

static void close_game(Game *game) {
    motech_engine_shutdown(game->engine);
    motech_engine_destroy(game->engine);
    free(game);
}

static uint64_t hash_of(const Game *game) {
    MoTechStateHash hash = {};
    CHECK(motech_state_hash(&game->set, &hash) == MOTECH_OK);
    return hash.total;
}

static MoTechTickEntry key_entry(uint32_t code, float value) {
    const bool stick = code == KEY_TURN;
    return (MoTechTickEntry){
        .kind = MOTECH_TICK_ENTRY_EVENT,
        .event = {.type = stick ? MOTECH_INPUT_AXIS : MOTECH_INPUT_BUTTON,
                  .device = stick ? MOTECH_DEVICE_GAMEPAD : MOTECH_DEVICE_KEYBOARD,
                  .code = code,
                  .value = value}};
}

/* Runs the next tick with what the player really did. */
static void run_tick(Game *game) {
    const uint64_t at = motech_engine_tick_count(game->engine);
    MoTechTickEntry entries[1];
    size_t count = 0;
    if (at == 30 || at == 33) {
        entries[count++] = key_entry(KEY_JUMP, at == 30 ? 1 : 0);
    } else if (at == 40) {
        entries[count++] = key_entry(KEY_TURN, 0.5f);
    }
    CHECK(motech_engine_run_tick(game->engine, entries, count) == MOTECH_OK);
}

/* Runs ticks with a wrong guess, goes back and leaves the game as it was. */
static void guess_wrong(Game *game, uint8_t *block) {
    size_t size = 0;
    const uint64_t before = hash_of(game);
    CHECK(motech_state_save(&game->set, block, SAVE_BYTES, &size) == MOTECH_OK);
    const MoTechTickEntry wrong = key_entry(KEY_WRECK, 1);
    CHECK(motech_engine_run_tick(game->engine, &wrong, 1) == MOTECH_OK);
    for (uint32_t i = 1; i < GUESSED; i++) {
        run_tick(game);
    }
    CHECK(hash_of(game) != before);
    CHECK(motech_state_restore(&game->set, block, size) == MOTECH_OK);
    CHECK(hash_of(game) == before);
}

static uint32_t field_bits(const Game *game, MoaEntity entity, const char *behavior,
                           const char *name) {
    MoaValue value = {};
    const MoTechMoaField field = {entity, behavior, name};
    CHECK(motech_moa_field(game->level.moa, &field, &value) == MOTECH_OK);
    uint32_t bits = (uint32_t)value.as.natural;
    if (value.kind == MOA_F32) {
        memcpy(&bits, &value.as.f32, sizeof bits);
    }
    return bits;
}

static float field_real(const Game *game, MoaEntity entity, const char *behavior,
                        const char *name) {
    const uint32_t bits = field_bits(game, entity, behavior, name);
    float value = 0;
    memcpy(&value, &bits, sizeof value);
    return value;
}

static constexpr MoTechTickRate RATE = {16, MOTECH_NS_PER_SECOND};

static uint32_t cue_of(const char *name) {
    return (uint32_t)motech_state_mix(MOTECH_STATE_HASH_START, name, strlen(name));
}

/* True when the elevator hums after the tick with this index. */
static bool moves_after(uint32_t tick) {
    return (tick + 1) / LEG_TICKS % 2 == 1;
}

/* The lamp buzzes all the time and the lift hums while it moves. Nothing else repeats. */
static void check_loops(const Game *game, bool moving) {
    uint32_t count = 0;
    const MoTechMoaLoop *loops = motech_moa_loops(game->level.moa, &count);
    CHECK(count == (moving ? 2 : 1));
    uint32_t buzz = 0;
    uint32_t hum = 0;
    for (uint32_t i = 0; i < count; i++) {
        CHECK(loops[i].entity == ELEVATOR);
        CHECK(i == 0 || loops[i - 1].value < loops[i].value);
        buzz += loops[i].value == cue_of("lamp_buzz") ? 1 : 0;
        hum += loops[i].value == cue_of("lift_move") ? 1 : 0;
    }
    CHECK(buzz == 1 && hum == (moving ? 1 : 0));
}

/* What the level looks like after its last tick. */
static void check_end(const Game *game) {
    const Level *level = &game->level;
    char fault[LINE_BYTES];
    text_of(0, "fault", fault, sizeof fault);
    if (strcmp(level->fault, fault) != 0) {
        (void)fprintf(stderr, "logged %s\n", level->fault);
    }
    CHECK(strcmp(level->fault, fault) == 0);
    CHECK(level->memory.trips[LIFT] == 2 && level->memory.height[LIFT] == 0);
    CHECK(field_bits(game, LIFT, "Lift", "phase") == 0);
    CHECK(level->memory.light == 0.5f);
    CHECK(level->memory.counted[4] == number_of(0, "shots"));
    CHECK(level->memory.pool[4] == 0 && level->memory.counted[5] == 0);
    CHECK(motech_moa_count(level->moa) == 6);
    CHECK(level->heard[FLASH] == level->memory.counted[4]);
}

static void check_probe(const Game *game) {
    static const char NAME[] = "Probe";
    CHECK(field_real(game, PROBE, NAME, "step_s") == 0.0625f);
    CHECK(field_real(game, PROBE, NAME, "height") == 1.5f);
    CHECK(field_real(game, PROBE, NAME, "speed") == 5.0f);
    CHECK(field_real(game, PROBE, NAME, "turn") == 0.5f);
    CHECK(field_bits(game, PROBE, NAME, "jumps") == 1);
    CHECK(field_bits(game, PROBE, NAME, "held") == 3);
    CHECK(field_bits(game, PROBE, NAME, "luck") > 0);
}

/* Plays the level straight through. Writes the hash after each tick and the state in the middle. */
static void check_first_run(uint64_t hashes[TICKS], uint8_t *middle, size_t *size,
                            uint32_t heard[3]) {
    Game *game = open_game(RATE, false);
    for (uint32_t i = 0; i < TICKS; i++) {
        if (i == MIDDLE) {
            CHECK(motech_state_save(&game->set, middle, SAVE_BYTES, size) == MOTECH_OK);
        }
        run_tick(game);
        hashes[i] = hash_of(game);
        check_loops(game, moves_after(i));
        if (i == 4) {
            /* the signal reached the lift after the handler of the zone and before the tick */
            CHECK(field_bits(game, LIFT, "Lift", "phase") == 1);
            CHECK(field_real(game, LIFT, "Lift", "left_s") == 0.5f - 0.0625f);
        }
    }
    check_end(game);
    check_probe(game);
    CHECK(game->level.faults == 1 && game->level.refused_cues == 2);
    memcpy(heard, game->level.heard, sizeof game->level.heard);
    (void)printf("test_moa: %" PRIu32 " ticks, %" PRIu32 " sounds, %" PRIu32
                 " flashes, %zu bytes, hash 0x%016" PRIx64 "\n",
                 TICKS, heard[SOUND], heard[FLASH], *size, hashes[TICKS - 1]);
    CHECK(hashes[TICKS - 1] == LEVEL_HASH);
    close_game(game);
}

/* The same level with wrong guesses gives the same hashes, and each sound is heard once. */
static void check_rollback(const uint64_t hashes[TICKS], const uint32_t heard[3], uint8_t *block) {
    Game *game = open_game(RATE, false);
    for (uint32_t i = 0; i < TICKS; i++) {
        if (i % GUESS_EVERY == 0) {
            guess_wrong(game, block);
        }
        run_tick(game);
        CHECK(hash_of(game) == hashes[i]);
        check_loops(game, moves_after(i));
    }
    check_end(game);
    CHECK(memcmp(heard, game->level.heard, sizeof game->level.heard) == 0);
    close_game(game);
}

/* A new game takes the saved state and plays on. */
static void check_load(const uint64_t hashes[TICKS], const uint8_t *middle, size_t size) {
    Game *game = open_game(RATE, false);
    CHECK(motech_state_restore(&game->set, middle, size) == MOTECH_OK);
    CHECK(hash_of(game) == hashes[MIDDLE - 1]);
    check_loops(game, moves_after(MIDDLE - 1));
    for (uint32_t i = MIDDLE; i < TICKS; i++) {
        run_tick(game);
        CHECK(hash_of(game) == hashes[i]);
        check_loops(game, moves_after(i));
    }
    close_game(game);
}

/* dt comes from the two integers of the rate, and a full waiting list refuses an event. */
static void check_rate_and_flood(void) {
    const MoTechTickRate rate = {60000, 1001 * MOTECH_NS_PER_SECOND};
    Game *game = open_game(rate, true);
    for (int i = 0; i < 5; i++) {
        run_tick(game);
    }
    CHECK(field_real(game, PROBE, "Probe", "step_s") == (float)(1001.0 / 60000.0));
    CHECK(game->level.flooded == MAX_EVENTS);
    close_game(game);
}

/* ---- the refusals ---- */

/* Bytes that are no saved state are refused and change nothing. */
static void check_bad_states(Game *game) {
    enum { AT_UNIT = 24 + 16, AT_STOPPED = 24 + 24, AT_BYTES = 24 + 28, AT_COUNT = 16 };
    enum { AT_LOOPS = 20, LOOP_BYTES = 16, AT_ZERO = 12 };
    static const size_t PLACES[] = {0, 4, AT_COUNT, AT_LOOPS, AT_UNIT, AT_STOPPED, AT_BYTES};
    const MoTechStatePart *part = &game->level.parts[0];
    uint8_t *block = calloc(1, part->max_bytes);
    if (block == nullptr) {
        exit(EXIT_FAILURE);
    }
    size_t size = 0;
    uint64_t before = 0;
    uint64_t after = 0;
    CHECK(part->save(part->self, block, part->max_bytes, &size) == MOTECH_OK);
    CHECK(part->save(part->self, block, size - 1, &size) == MOTECH_ERR_FULL);
    CHECK(part->hash(part->self, &before) == MOTECH_OK);
    for (size_t i = 0; i < sizeof PLACES / sizeof *PLACES; i++) {
        block[PLACES[i]] ^= 0x40;
        CHECK(part->restore(part->self, block, size) == MOTECH_ERR_FORMAT);
        block[PLACES[i]] ^= 0x40;
    }
    /* the last record is a repeating cue: its filling holds no bits */
    block[size - LOOP_BYTES + AT_ZERO] ^= 0x40;
    CHECK(part->restore(part->self, block, size) == MOTECH_ERR_FORMAT);
    block[size - LOOP_BYTES + AT_ZERO] ^= 0x40;
    for (size_t cut = 0; cut < size; cut += 8) {
        CHECK(part->restore(part->self, block, cut) == MOTECH_ERR_FORMAT);
    }
    CHECK(part->hash(part->self, &after) == MOTECH_OK && before == after);
    CHECK(part->restore(part->self, block, size) == MOTECH_OK);
    CHECK(part->hash(part->self, &after) == MOTECH_OK && before == after);
    free(block);
}

/* An entity that goes takes its cues along, and a restore brings both back. */
static void check_teardown(void) {
    static uint8_t block[SAVE_BYTES];
    Game *game = open_game(RATE, false);
    for (uint32_t i = 0; i < LEG_TICKS; i++) {
        run_tick(game);
    }
    check_loops(game, true);
    size_t size = 0;
    const uint64_t humming = hash_of(game);
    CHECK(motech_state_save(&game->set, block, SAVE_BYTES, &size) == MOTECH_OK);
    CHECK(motech_moa_detach(game->level.moa, ELEVATOR) == MOTECH_OK);
    uint32_t count = 1;
    (void)motech_moa_loops(game->level.moa, &count);
    CHECK(count == 0 && hash_of(game) != humming);
    CHECK(motech_moa_detach(game->level.moa, ELEVATOR) == MOTECH_ERR_NOT_FOUND);
    CHECK(motech_state_restore(&game->set, block, size) == MOTECH_OK);
    check_loops(game, true);
    CHECK(hash_of(game) == humming);
    CHECK(motech_moa_loops(game->level.moa, nullptr) == nullptr);
    CHECK(motech_moa_loops(nullptr, &count) == nullptr && count == 0);
    close_game(game);
}

/* A cue past max_loops is logged and does not repeat. */
static void check_full_loops(void) {
    Game *game = open_game_of(RATE, false, 1);
    for (uint32_t i = 0; i < LEG_TICKS; i++) {
        run_tick(game);
    }
    check_loops(game, false);
    CHECK(game->level.refused_loops == 2);
    close_game(game);
}

static void check_bad_configs(Level *level) {
    MoTechMoa *moa = nullptr;
    MoTechMoaConfig config = config_of(level);
    config.table.struct_size = 0;
    CHECK(motech_moa_create(&config, &moa) == MOTECH_ERR_CONTRACT);
    config = config_of(level);
    config.scene.travel = nullptr;
    CHECK(motech_moa_create(&config, &moa) == MOTECH_ERR_CONTRACT);
    config = config_of(level);
    config.max_loops = 0;
    CHECK(motech_moa_create(&config, &moa) == MOTECH_ERR_INVALID);
    config = config_of(level);
    config.limits.state_bytes = UINT32_MAX;
    CHECK(motech_moa_create(&config, &moa) == MOTECH_ERR_INVALID);
    config = config_of(level);
    config.limits.fuel_per_event = 0;
    CHECK(motech_moa_create(&config, &moa) == MOTECH_ERR_FORMAT);
    /* a table with another engine part, and one that ends early */
    config = config_of(level);
    char *table = malloc(config.capabilities_bytes);
    if (table == nullptr) {
        exit(EXIT_FAILURE);
    }
    memcpy(table, config.capabilities, config.capabilities_bytes);
    config.capabilities = table;
    config.capabilities_bytes -= 8; /* past the brackets and line ends that close it */
    CHECK(motech_moa_create(&config, &moa) == MOTECH_ERR_FORMAT);
    table[motech_moa_engine_table[0].size / 2] ^= 1;
    CHECK(motech_moa_create(&config, &moa) == MOTECH_ERR_VERSION);
    free(table);
    CHECK(moa == nullptr);
}

/* A title without sound offers no cues, so a script that plays one is refused at load. The same
 * script loads when nothing else changes. */
static void check_offer(Level *level, bool cues) {
    MoTechMoa *moa = nullptr;
    MoTechMoaConfig config = config_of(level);
    config.cues.find = cues ? find_cue : nullptr;
    CHECK(motech_moa_create(&config, &moa) == MOTECH_OK);
    if (moa != nullptr) {
        CHECK(motech_moa_bind_query(moa, "play::mechanism@1", "path", answer, nullptr) ==
              MOTECH_OK);
        CHECK(load(moa, "lift", GRANTS[0]) == (cues ? MOTECH_OK : MOTECH_ERR_FORMAT));
    }
    motech_moa_destroy(moa);
}

static void check_refusals(void) {
    Game *game = open_game(RATE, false);
    MoTechMoa *moa = game->level.moa;
    static const char PLAY_DAMAGE[] = "play::damage@1";
    CHECK(motech_moa_bind_command(moa, GRANTS[0], "travel", effect, nullptr) == MOTECH_ERR_INVALID);
    CHECK(motech_moa_bind_command(moa, PLAY_DAMAGE, "none", effect, nullptr) ==
          MOTECH_ERR_NOT_FOUND);
    CHECK(motech_moa_bind_query(moa, PLAY_DAMAGE, "hurt", answer, nullptr) == MOTECH_ERR_NOT_FOUND);
    CHECK(motech_moa_event(moa, PLAY_DAMAGE, "none") == MOTECH_ERR_NOT_FOUND);
    CHECK(load(moa, "lift", GRANTS[0]) == MOTECH_ERR_EXISTS);
    const MoaFile *table = file_named("moa.capabilities.json");
    const MoTechMoaSource bad = {.name = "bad", .wasm = table->bytes, .size = table->size};
    CHECK(motech_moa_load(moa, &bad) == MOTECH_ERR_FORMAT);
    CHECK(motech_moa_attach(moa, "none", "Lift", EXTRA) == MOTECH_ERR_NOT_FOUND);
    CHECK(motech_moa_attach(moa, "lift", "Probe", EXTRA) == MOTECH_ERR_NOT_FOUND);
    CHECK(motech_moa_attach(moa, "lift", "Lift", LIFT) == MOTECH_ERR_EXISTS);
    CHECK(motech_moa_attach(moa, "lift", "Lift", 0) == MOTECH_ERR_INVALID);
    CHECK(motech_moa_detach(moa, EXTRA) == MOTECH_ERR_NOT_FOUND);
    /* the event touch takes an entity */
    MoTechMoaEvent event = {.event = motech_moa_event(moa, GRANTS[0], "touch")};
    CHECK(motech_moa_send(moa, ZONE, &event) == MOTECH_ERR_INVALID);
    event.count = MOTECH_MOA_ARGS_MAX + 1;
    CHECK(motech_moa_send(moa, ZONE, &event) == MOTECH_ERR_INVALID);
    check_bad_states(game);
    check_bad_configs(&game->level);
    check_offer(&game->level, false);
    check_offer(&game->level, true);
    close_game(game);
}

int main(void) {
    static uint8_t middle[SAVE_BYTES];
    static uint8_t block[SAVE_BYTES];
    static uint64_t hashes[TICKS];
    uint32_t heard[3] = {};
    size_t size = 0;
    const MoaFile *file = file_named("level.json");
    const int rc = motech_json_read((const char *)file->bytes, file->size,
                                    (MoTechJsonRoom){g_nodes, NODES}, &g_json);
    if (rc != MOTECH_OK) {
        (void)fprintf(stderr, "level.json: %s\n", motech_status_name(rc));
        return EXIT_FAILURE;
    }
    check_first_run(hashes, middle, &size, heard);
    check_rollback(hashes, heard, block);
    check_load(hashes, middle, size);
    check_rate_and_flood();
    check_teardown();
    check_full_loops();
    check_refusals();
    if (g_failures > 0) {
        (void)fprintf(stderr, "%d checks failed\n", g_failures);
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}
