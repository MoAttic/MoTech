#include "internal.h"

#include <inttypes.h>
#include <stdlib.h>
#include <string.h>

#include "motech/text.h"

/** What every module name of a game starts with. */
static const char PLAY[] = "play::";
/** The module that every script gets its start and its ticks from. */
static const char ENTITY_MODULE[] = "engine::entity@1";

void motech_moa_log(const MoTechMoa *moa, int level, const char *line) {
    moa->config.host->log(moa->config.host, level, line);
}

bool motech_moa_name(char out[MOTECH_MOA_NAME_BYTES], const char *text, size_t size) {
    if (size == 0 || size >= MOTECH_MOA_NAME_BYTES) {
        return false;
    }
    memset(out, 0, MOTECH_MOA_NAME_BYTES);
    memcpy(out, text, size);
    return true;
}

/** Logs why the runtime refused something. */
static void log_error(const MoTechMoa *moa, const char *what, const MoaError *error) {
    char line[MOA_LINE_BYTES];
    motech_text_message(line, sizeof line, "moa: %s: MOA%d %s", what, error->code, error->text);
    motech_moa_log(moa, MOTECH_LOG_ERROR, line);
}

/** Answers the runtime whether an entity lives. */
static bool is_alive(void *user, MoaEntity entity) {
    const MoTechMoa *moa = user;
    return moa->config.scene.alive(moa->config.scene.self, entity);
}

/** Logs a fault with all that finds it in the source. */
static void report_fault(void *user, const MoaFault *fault) {
    const MoTechMoa *moa = user;
    char line[MOA_LINE_BYTES];
    motech_text_message(line, sizeof line,
                        "moa: fault MOA%d at %s.moa:%" PRIu32
                        " in %.*s, event %.*s, entity %" PRIu64 ", tick %" PRIu64,
                        fault->code, moa->source->name, fault->line, (int)fault->behavior_size,
                        fault->behavior, (int)fault->event_size, fault->event, fault->entity,
                        fault->tick);
    motech_moa_log(moa, MOTECH_LOG_ERROR, line);
}

/** True when the scene has every callback and its random numbers. */
static bool scene_whole(const MoTechMoaScene *scene) {
    const bool asks = scene->alive && scene->is_player && scene->may_act;
    const bool moves = scene->at_goal && scene->travel && scene->show;
    const bool lights = scene->light_level && scene->set_light;
    const bool places = scene->place && scene->random != nullptr;
    const bool acts = moves && lights;
    return asks && acts && places;
}

/** True when the parts that a config offers name what they need. */
static bool offers_whole(const MoTechMoaConfig *config) {
    const MoTechMoaCues *cues = &config->cues;
    const bool cues_fit = cues->find == nullptr || cues->sound_kind != cues->light_kind;
    const bool bodies_fit = config->bodies.find == nullptr || config->bodies.physics != nullptr;
    return cues_fit && bodies_fit;
}

/** The bytes of the engine table before the two brackets that end it. A joined table goes on there.
 */
static size_t engine_head(void) {
    const MoaFile *table = &motech_moa_engine_table[0];
    size_t size = table->size;
    for (const char *bracket = "}]"; *bracket != '\0'; bracket++) {
        while (size > 0 && table->bytes[size - 1] != (uint8_t)*bracket) {
            size--;
        }
        size -= size > 0 ? 1 : 0;
    }
    while (size > 0 && table->bytes[size - 1] <= ' ') {
        size--;
    }
    return size;
}

/** Checks a config, apart from its table of capabilities. */
static int check_config(const MoTechMoaConfig *config) {
    const int rc =
        motech_table_check(&config->table, MOTECH_TABLE_BYTES_THROUGH(MoTechMoaConfig, controls));
    if (rc != MOTECH_OK) {
        return rc;
    }
    const bool counted =
        config->max_instances > 0 && config->max_events > 0 && config->max_loops > 0;
    if (config->host == nullptr || config->capabilities == nullptr || !counted) {
        return MOTECH_ERR_INVALID;
    }
    if (!scene_whole(&config->scene) || !offers_whole(config)) {
        return MOTECH_ERR_CONTRACT;
    }
    return MOTECH_OK;
}

/** Makes the runtime from the table and binds the engine modules. */
static int open_runtime(MoTechMoa *moa) {
    const MoTechMoaConfig *config = &moa->config;
    const size_t head = engine_head();
    if (config->capabilities_bytes < head ||
        memcmp(config->capabilities, motech_moa_engine_table[0].bytes, head) != 0) {
        motech_moa_log(moa, MOTECH_LOG_ERROR,
                       "moa: the capability table was not joined for this plugin");
        return MOTECH_ERR_VERSION;
    }
    const MoaHost host = {
        .user = moa, .alive = is_alive, .report = report_fault, .limits = config->limits};
    MoaError error = {};
    moa->runtime = moa_runtime_new(&host, config->capabilities, config->capabilities_bytes, &error);
    if (moa->runtime == nullptr || !motech_moa_bind_engine(moa, &error)) {
        log_error(moa, "the capability table", &error);
        return MOTECH_ERR_FORMAT;
    }
    moa->start = moa_event(moa->runtime, ENTITY_MODULE, "start");
    moa->tick = moa_event(moa->runtime, ENTITY_MODULE, "tick");
    return MOTECH_OK;
}

int motech_moa_create(const MoTechMoaConfig *config, MoTechMoa **out) {
    if (config == nullptr || out == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    int rc = check_config(config);
    if (rc != MOTECH_OK) {
        return rc;
    }
    MoTechMoa *moa = calloc(1, sizeof *moa);
    if (moa == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    moa->config = *config;
    moa->next_serial = 1;
    moa->cue_tick = UINT64_MAX;
    moa->slots = calloc(config->max_instances, sizeof *moa->slots);
    moa->spare = calloc(config->max_instances, sizeof *moa->spare);
    moa->waiting = calloc(config->max_events, sizeof *moa->waiting);
    moa->loops = calloc(config->max_loops, sizeof *moa->loops);
    const bool listed = moa->slots && moa->spare;
    const bool room = listed && moa->waiting && moa->loops;
    MoTechStatePart part = {};
    rc = room ? motech_moa_state_part(moa, &part) : MOTECH_ERR_NOMEM;
    if (rc == MOTECH_OK) {
        rc = open_runtime(moa);
    }
    if (rc != MOTECH_OK) {
        motech_moa_destroy(moa);
        return rc;
    }
    moa->config.capabilities = nullptr; /* the runtime has a copy */
    *out = moa;
    return MOTECH_OK;
}

void motech_moa_destroy(MoTechMoa *moa) {
    if (moa == nullptr) {
        return;
    }
    moa_runtime_free(moa->runtime);
    while (moa->units != nullptr) {
        MoaUnit *unit = moa->units;
        moa->units = unit->next;
        free(unit);
    }
    free(moa->slots);
    free(moa->spare);
    free(moa->waiting);
    free(moa->loops);
    free(moa);
}

/** Checks what a game wants to bind. */
static bool can_bind(const MoTechMoa *moa, const char *module, const char *name) {
    const bool named = moa != nullptr && module != nullptr && name != nullptr;
    return named && strncmp(module, PLAY, sizeof PLAY - 1) == 0;
}

/** Turns the result of a bind into a status and logs a refusal. */
static int bind_status(const MoTechMoa *moa, bool bound, const MoaError *error) {
    if (!bound) {
        log_error(moa, "a function of the game", error);
    }
    return bound ? MOTECH_OK : MOTECH_ERR_NOT_FOUND;
}

int motech_moa_bind_query(MoTechMoa *moa, const char *module, const char *name, MoaQuery query,
                          void *user) {
    if (!can_bind(moa, module, name) || query == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    MoaError error = {};
    const bool bound = moa_bind_query(moa->runtime, module, name, query, user, &error);
    return bind_status(moa, bound, &error);
}

int motech_moa_bind_command(MoTechMoa *moa, const char *module, const char *name,
                            MoaCommand command, void *user) {
    if (!can_bind(moa, module, name) || command == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    MoaError error = {};
    const bool bound = moa_bind_command(moa->runtime, module, name, command, user, &error);
    return bind_status(moa, bound, &error);
}

int motech_moa_event(const MoTechMoa *moa, const char *module, const char *name) {
    if (moa == nullptr || module == nullptr || name == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    const int event = moa_event(moa->runtime, module, name);
    return event >= 0 ? event : MOTECH_ERR_NOT_FOUND;
}

/** True when a module with the name or the bytes is loaded. */
static bool is_loaded(const MoTechMoa *moa, const char *name, uint64_t digest) {
    const MoaUnit *unit = moa->units;
    while (unit != nullptr && unit->digest != digest && strcmp(unit->name, name) != 0) {
        unit = unit->next;
    }
    return unit != nullptr;
}

/** True when a source has a name, bytes and a list for its grants. */
static bool source_whole(const MoTechMoaSource *source) {
    const bool filled = source->name != nullptr && source->wasm != nullptr && source->size > 0;
    const bool listed = source->grants != nullptr || source->grant_count == 0;
    return filled && listed;
}

int motech_moa_load(MoTechMoa *moa, const MoTechMoaSource *source) {
    if (moa == nullptr || source == nullptr || !source_whole(source)) {
        return MOTECH_ERR_INVALID;
    }
    if (moa->active) {
        return MOTECH_ERR_CONTRACT;
    }
    MoaUnit *unit = calloc(1, sizeof *unit);
    if (unit == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    int rc = MOTECH_OK;
    unit->digest = motech_state_mix(MOTECH_STATE_HASH_START, source->wasm, source->size);
    if (!motech_moa_name(unit->name, source->name, strlen(source->name))) {
        rc = MOTECH_ERR_INVALID;
    } else if (is_loaded(moa, unit->name, unit->digest)) {
        rc = MOTECH_ERR_EXISTS;
    } else {
        MoaError error = {};
        unit->module = moa_module_load(moa->runtime, source->wasm, source->size, source->grants,
                                       source->grant_count, &error);
        if (unit->module == nullptr) {
            log_error(moa, unit->name, &error);
            rc = MOTECH_ERR_FORMAT;
        }
    }
    if (rc != MOTECH_OK) {
        free(unit);
        return rc;
    }
    unit->next = moa->units;
    moa->units = unit;
    return MOTECH_OK;
}
