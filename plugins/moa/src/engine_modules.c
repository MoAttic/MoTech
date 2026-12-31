#include "internal.h"

#include <string.h>

#include "motech/text.h"

/*
 * The functions behind the engine modules. motech_moa_create holds the table of the game to
 * engine.capabilities.json, so each function gets the count and the kinds that it reads here.
 */

/** The percent values of a draw. */
constexpr uint32_t PERCENT_END = 100;
/** Keeps the draws of scripts apart from the tags of the game. */
constexpr uint32_t RANDOM_TAG = 0x4d6f4100u;

static const char ENTITY[] = "engine::entity@1";
static const char LIGHT[] = "engine::light@1";
static const char RANDOM[] = "engine::random@1";
static const char SOUND[] = "engine::sound@1";
static const char PHYSICS[] = "engine::physics@1";
static const char INPUT[] = "engine::input@1";

/** The struct Vec3 of engine::physics. */
typedef struct ScriptVec3 {
    float x, y, z;
} ScriptVec3;

/* ---- engine::entity ---- */

/** Tells whether a person controls the target. */
static bool is_player(void *user, const MoaValue *args, size_t, MoaValue *result, void *) {
    const MoTechMoaScene *scene = &((const MoTechMoa *)user)->config.scene;
    result->as.boolean = scene->is_player(scene->self, args[0].as.entity);
    return true;
}

/** Tells whether the actor may use the thing. */
static bool may_act(void *user, const MoaValue *args, size_t, MoaValue *result, void *) {
    const MoTechMoaScene *scene = &((const MoTechMoa *)user)->config.scene;
    result->as.boolean = scene->may_act(scene->self, args[0].as.entity, args[1].as.entity);
    return true;
}

/** Tells whether the last way of the target ended. */
static bool at_goal(void *user, const MoaValue *args, size_t, MoaValue *result, void *) {
    const MoTechMoaScene *scene = &((const MoTechMoa *)user)->config.scene;
    result->as.boolean = scene->at_goal(scene->self, args[0].as.entity);
    return true;
}

/** Sends the target on its way. */
static void travel(void *user, const MoaValue *args, size_t) {
    enum { RISE = 1, RUN, HEADING, SECONDS };
    const MoTechMoaScene *scene = &((const MoTechMoa *)user)->config.scene;
    const MoTechMoaTravel way = {.rise_m = args[RISE].as.f32,
                                 .run_m = args[RUN].as.f32,
                                 .heading_rad = args[HEADING].as.f32,
                                 .seconds = args[SECONDS].as.f32};
    scene->travel(scene->self, args[0].as.entity, &way);
}

/** Shows or hides the target. */
static void show(void *user, const MoaValue *args, size_t) {
    const MoTechMoaScene *scene = &((const MoTechMoa *)user)->config.scene;
    scene->show(scene->self, args[0].as.entity, args[1].as.boolean);
}

/* ---- cues ---- */

/** Counts a cue of this tick and gives it a serial. The same cue at the same entity has the same
 * serial in every run of the tick, whatever else plays, so a rollback never plays it twice. */
static bool cue_serial(MoTechMoa *moa, const MoTechTickEvent *event, uint32_t *serial) {
    if (moa->cue_tick != event->tick) {
        moa->cue_tick = event->tick;
        moa->cue_count = 0;
    }
    if (moa->cue_count == MOTECH_TICK_EVENTS_MAX) {
        return false;
    }
    uint32_t key[2] = {event->value, 0};
    for (uint32_t i = 0; i < moa->cue_count; i++) {
        const MoaCue *cue = &moa->cues[i];
        const bool at_same = cue->kind == event->kind && cue->entity == event->entity;
        key[1] += at_same && cue->value == event->value ? 1 : 0;
    }
    moa->cues[moa->cue_count++] =
        (MoaCue){.kind = event->kind, .entity = event->entity, .value = event->value};
    *serial = (uint32_t)motech_state_mix(MOTECH_STATE_HASH_START, key, sizeof key);
    return true;
}

/** Logs why a cue does not play. */
static void refuse_cue(const MoTechMoa *moa, const char *name, const char *why) {
    char line[MOA_LINE_BYTES];
    motech_text_message(line, sizeof line, "moa: the cue \"%s\" %s", name, why);
    motech_moa_log(moa, MOTECH_LOG_WARN, line);
}

/** A cue that a script names. */
typedef struct Cue {
    char name[MOTECH_MOA_NAME_BYTES];
    uint32_t value;
} Cue;

/** Asks the game for the value of a cue, or logs that it has none. */
static bool find_cue(const MoTechMoa *moa, uint32_t kind, const MoaValue *text, Cue *out) {
    const MoTechMoaCues *cues = &moa->config.cues;
    const bool known = motech_moa_name(out->name, text->bytes, text->size) &&
                       cues->find(cues->self, kind, out->name, &out->value);
    if (!known) {
        refuse_cue(moa, out->name, "is unknown");
    }
    return known;
}

/** Sends a cue out of the tick, or logs why it does not play. */
static void play_cue(MoTechMoa *moa, uint32_t kind, const MoaValue *args) {
    const MoTechMoaConfig *config = &moa->config;
    const MoaEntity entity = args[0].as.entity;
    MoTechTickEvent event = {.tick = config->host->tick(config->host),
                             .kind = kind,
                             .entity = (uint32_t)entity,
                             .position = config->scene.place(config->scene.self, entity)};
    Cue cue = {};
    if (!find_cue(moa, kind, &args[1], &cue)) {
        return;
    }
    event.value = cue.value;
    const bool counted = cue_serial(moa, &event, &event.serial);
    if (!counted || config->host->emit(config->host, &event) != MOTECH_OK) {
        refuse_cue(moa, cue.name, "came outside a tick or past the events of one");
    }
}

/** Plays a sound cue at the target. */
static void play_sound(void *user, const MoaValue *args, size_t) {
    MoTechMoa *moa = user;
    play_cue(moa, moa->config.cues.sound_kind, args);
}

/** Repeats a sound cue at the target. */
static void play_loop(void *user, const MoaValue *args, size_t) {
    MoTechMoa *moa = user;
    Cue cue = {};
    if (find_cue(moa, moa->config.cues.sound_kind, &args[1], &cue) &&
        !motech_moa_loop_start(moa, args[0].as.entity, cue.value)) {
        refuse_cue(moa, cue.name, "does not repeat past max_loops");
    }
}

/** Ends a repeating sound cue of the target. */
static void stop_loop(void *user, const MoaValue *args, size_t) {
    MoTechMoa *moa = user;
    Cue cue = {};
    if (find_cue(moa, moa->config.cues.sound_kind, &args[1], &cue)) {
        motech_moa_loop_stop(moa, args[0].as.entity, cue.value);
    }
}

/** Plays a light cue at the target. */
static void flash(void *user, const MoaValue *args, size_t) {
    MoTechMoa *moa = user;
    play_cue(moa, moa->config.cues.light_kind, args);
}

/* ---- engine::light and engine::random ---- */

/** Reads the level of a light group. */
static bool light_level(void *user, const MoaValue *args, size_t, MoaValue *result, void *) {
    const MoTechMoaScene *scene = &((const MoTechMoa *)user)->config.scene;
    result->as.f32 =
        scene->light_level(scene->self, args[0].as.entity, (uint32_t)args[1].as.natural);
    return true;
}

/** Sets the level of a light group. Group 0 is static. */
static void set_group(void *user, const MoaValue *args, size_t) {
    const MoTechMoa *moa = user;
    const uint32_t group = (uint32_t)args[1].as.natural;
    if (group == 0) {
        motech_moa_log(moa, MOTECH_LOG_WARN, "moa: light group 0 is static and keeps its level");
        return;
    }
    moa->config.scene.set_light(moa->config.scene.self, group, args[2].as.f32);
}

/** Draws a percent value that the seed, the tick, the target and the salt fix. */
static bool percent(void *user, const MoaValue *args, size_t, MoaValue *result, void *) {
    const MoTechSharedRandom *random = ((const MoTechMoa *)user)->config.scene.random;
    const uint32_t tag = RANDOM_TAG ^ (uint32_t)args[1].as.natural;
    MoTechRng rng =
        motech_shared_random_keyed(random, random->step, (uint32_t)args[0].as.entity, tag);
    uint32_t value = 0;
    const int rc = motech_rng_range_u32(&rng, 0, PERCENT_END, &value);
    result->as.natural = value;
    return rc == MOTECH_OK;
}

/* ---- engine::physics ---- */

/** Finds the body of an entity. */
static bool body_of(const MoTechMoa *moa, MoaEntity entity, MoTechBodyId *body) {
    const MoTechMoaBodies *bodies = &moa->config.bodies;
    return bodies->find(bodies->self, entity, body);
}

/** Reads the body of an entity. */
static bool read_body(const MoTechMoa *moa, MoaEntity entity, MoTechBodyState *out) {
    const MoTechPhysicsState *physics = moa->config.bodies.physics;
    MoTechBodyId body = 0;
    return body_of(moa, entity, &body) &&
           physics->api->body_state(physics->world, body, out) == MOTECH_OK;
}

/** Writes a vector as the struct of the script. */
static void put_vec3(void *bytes, MoTechVec3 value) {
    const ScriptVec3 out = {value.x, value.y, value.z};
    memcpy(bytes, &out, sizeof out);
}

/** Reads where the body of the target is. */
static bool position(void *user, const MoaValue *args, size_t, MoaValue *, void *bytes) {
    MoTechBodyState state = {};
    const bool found = read_body(user, args[0].as.entity, &state);
    put_vec3(bytes, state.position);
    return found;
}

/** Reads how fast the body of the target moves. */
static bool velocity(void *user, const MoaValue *args, size_t, MoaValue *, void *bytes) {
    MoTechBodyState state = {};
    const bool found = read_body(user, args[0].as.entity, &state);
    put_vec3(bytes, state.velocity);
    return found;
}

/** Pushes the body of the target at its center. */
static void push(void *user, const MoaValue *args, size_t) {
    enum { X = 1, Y, Z };
    const MoTechMoa *moa = user;
    const MoTechPhysicsState *physics = moa->config.bodies.physics;
    const MoTechVec3 impulse = motech_vec3(args[X].as.f32, args[Y].as.f32, args[Z].as.f32);
    MoTechBodyId body = 0;
    if (!body_of(moa, args[0].as.entity, &body) ||
        physics->api->body_impulse(physics->world, body, impulse, nullptr) != MOTECH_OK) {
        motech_moa_log(moa, MOTECH_LOG_WARN, "moa: a push found no body that it can move");
    }
}

/* ---- engine::input ---- */

/** What a script asks of the controls: a map, or null for nobody, and a name. */
typedef struct Control {
    const MoTechInputMap *map;
    char name[MOTECH_MOA_NAME_BYTES];
} Control;

/** Reads the arguments of a question about the controls. */
static bool read_control(const MoTechMoa *moa, const MoaValue *args, Control *out) {
    const MoTechMoaControls *controls = &moa->config.controls;
    out->map = controls->find(controls->self, args[0].as.entity);
    return motech_moa_name(out->name, args[1].bytes, args[1].size);
}

/** Asks one question about an action. An entity that nobody controls holds none. */
static bool ask_action(const MoTechMoa *moa, const MoaValue *args,
                       bool (*ask)(const MoTechInputMap *, int), MoaValue *result) {
    Control control = {};
    if (!read_control(moa, args, &control)) {
        return false;
    }
    if (control.map == nullptr) {
        return true;
    }
    const int action = motech_input_find_action(control.map, control.name);
    result->as.boolean = action >= 0 && ask(control.map, action);
    return action >= 0;
}

/** Tells whether an action is held. */
static bool down(void *user, const MoaValue *args, size_t, MoaValue *result, void *) {
    return ask_action(user, args, motech_input_action_down, result);
}

/** Tells whether an action went down in this tick. */
static bool pressed(void *user, const MoaValue *args, size_t, MoaValue *result, void *) {
    return ask_action(user, args, motech_input_action_pressed, result);
}

/** Reads an axis. An entity that nobody controls has 0. */
static bool axis(void *user, const MoaValue *args, size_t, MoaValue *result, void *) {
    Control control = {};
    if (!read_control(user, args, &control)) {
        return false;
    }
    if (control.map == nullptr) {
        return true;
    }
    const int found = motech_input_find_axis(control.map, control.name);
    result->as.f32 = found >= 0 ? motech_input_axis_value(control.map, found) : 0;
    return found >= 0;
}

/* ---- the tables ---- */

/** What a config must offer for a function. */
typedef enum Offer { OFFER_SCENE, OFFER_CUES, OFFER_BODIES, OFFER_CONTROLS } Offer;

/** A query and what it needs. */
typedef struct QueryRow {
    const char *module;
    const char *name;
    MoaQuery query;
    Offer offer;
} QueryRow;

/** A command and what it needs. */
typedef struct CommandRow {
    const char *module;
    const char *name;
    MoaCommand command;
    Offer offer;
} CommandRow;

/** Tells whether the config offers a part. */
static bool offered(const MoTechMoaConfig *config, Offer offer) {
    const bool offers[] = {[OFFER_SCENE] = true,
                           [OFFER_CUES] = config->cues.find != nullptr,
                           [OFFER_BODIES] = config->bodies.find != nullptr,
                           [OFFER_CONTROLS] = config->controls.find != nullptr};
    return offers[offer];
}

bool motech_moa_bind_engine(MoTechMoa *moa, MoaError *error) {
    static const QueryRow QUERIES[] = {{ENTITY, "is_player", is_player, OFFER_SCENE},
                                       {ENTITY, "may_act", may_act, OFFER_SCENE},
                                       {ENTITY, "at_goal", at_goal, OFFER_SCENE},
                                       {LIGHT, "level", light_level, OFFER_SCENE},
                                       {RANDOM, "percent", percent, OFFER_SCENE},
                                       {PHYSICS, "position", position, OFFER_BODIES},
                                       {PHYSICS, "velocity", velocity, OFFER_BODIES},
                                       {INPUT, "down", down, OFFER_CONTROLS},
                                       {INPUT, "pressed", pressed, OFFER_CONTROLS},
                                       {INPUT, "axis", axis, OFFER_CONTROLS}};
    static const CommandRow COMMANDS[] = {
        {ENTITY, "travel", travel, OFFER_SCENE},      {ENTITY, "show", show, OFFER_SCENE},
        {LIGHT, "set_group", set_group, OFFER_SCENE}, {LIGHT, "flash", flash, OFFER_CUES},
        {SOUND, "play", play_sound, OFFER_CUES},      {SOUND, "play_loop", play_loop, OFFER_CUES},
        {SOUND, "stop", stop_loop, OFFER_CUES},       {PHYSICS, "push", push, OFFER_BODIES}};
    bool bound = true;
    for (size_t i = 0; bound && i < sizeof QUERIES / sizeof *QUERIES; i++) {
        const QueryRow *row = &QUERIES[i];
        bound = !offered(&moa->config, row->offer) ||
                moa_bind_query(moa->runtime, row->module, row->name, row->query, moa, error);
    }
    for (size_t i = 0; bound && i < sizeof COMMANDS / sizeof *COMMANDS; i++) {
        const CommandRow *row = &COMMANDS[i];
        bound = !offered(&moa->config, row->offer) ||
                moa_bind_command(moa->runtime, row->module, row->name, row->command, moa, error);
    }
    return bound;
}
