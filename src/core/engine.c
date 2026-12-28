/* motech:cartridge-boundary
 * The default simulation rate below is the one declared rate constant of the engine. */
#include "motech/engine.h"

#include <float.h>
#include <inttypes.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "engine_internal.h"
#include "motech/pack.h"
#include "motech/profiler.h"
#include "motech/text.h"

/* The default rate: DEFAULT_TICKS fixed steps in every second. */
constexpr uint64_t DEFAULT_TICKS = 60;
constexpr uint32_t DEFAULT_MAX_STEPS = 8;
constexpr uint64_t DECIMAL_BASE = 10;
constexpr size_t RATE_TEXT_BYTES = 48;
#define RNG_SEED_DEFAULT "0"
#define RNG_RESET_COMMAND "rng_reset"
constexpr unsigned SEED_WORD_BITS = 32;
constexpr size_t SEED_LOG_BYTES = 48;

constexpr double SECONDS_PER_NANOSECOND = 1e-9;

/* A frame this close to a cadence period is that period, within this part of the period at most. */
constexpr double SNAP_SECONDS = 400e-6;
constexpr double SNAP_PART = 1.0 / 16.0;
/* A snapped frame that ends this close to a tick boundary ends on it, again within a part. */
constexpr double DEADBAND_SECONDS = 100e-6;
constexpr double DEADBAND_PART = 1.0 / 64.0;
/* The cadences of a picture, in ticks per frame: double rate, equal rate and half rate. */
static const double CADENCE_TICKS[] = {0.5, 1.0, 2.0};

/** Reads the monotonic clock, which a change of the wall clock never moves. */
static double system_clock(void *user) {
    (void)user;
    struct timespec ts = {0, 0};
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
        abort(); /* the header promises a monotonic clock, so no other one stands in */
    }
    return (double)ts.tv_sec + (double)ts.tv_nsec * SECONDS_PER_NANOSECOND;
}

/** Folds the time of one clock into 64 bits. */
static uint64_t clock_bits(clockid_t clock) {
    struct timespec ts = {0, 0};
    (void)clock_gettime(clock, &ts);
    return (uint64_t)ts.tv_sec ^ ((uint64_t)ts.tv_nsec << SEED_WORD_BITS);
}

/** No portable entropy device exists in ISO C: mix the wall clock with the time since start. */
static uint64_t system_entropy(void *user) {
    (void)user;
    MoTechRng mixer;
    motech_rng_seed(&mixer, clock_bits(CLOCK_REALTIME), clock_bits(CLOCK_MONOTONIC));
    uint64_t high = motech_rng_next_u32(&mixer);
    uint64_t low = motech_rng_next_u32(&mixer);
    return (high << SEED_WORD_BITS) | low;
}

/** Writes one log line to standard error, the sink of an engine without its own. */
static void stderr_log(void *user, int level, const char *message) {
    static const char *const names[] = {"debug", "info", "warn", "error"};
    (void)user;
    if (level < 0 || level > MOTECH_LOG_ERROR) {
        level = MOTECH_LOG_ERROR;
    }
    (void)fprintf(stderr, "[%s] %s\n", names[level], message);
}

/** The engine behind a host table. */
static MoTechEngine *self_of(const MoTechHost *host) {
    return (MoTechEngine *)host->engine;
}

/** Sends a plugin message to the console and the log sink. */
static void host_log(const MoTechHost *host, int level, const char *message) {
    MoTechEngine *e = self_of(host);
    const char *text = message ? message : "";
    motech_console_log(e->console, text);
    e->cfg.log(e->cfg.log_user, level, text);
}

/** Registers a cvar for a plugin. */
static const MoTechCvar *host_cvar_register(const MoTechHost *host, const char *name,
                                            const char *def, uint32_t flags) {
    return motech_cvar_register(self_of(host)->cvars, name, def, flags);
}

/** Sets a cvar for a plugin. */
static int host_cvar_set(const MoTechHost *host, const char *name, const char *value) {
    return motech_cvar_set(self_of(host)->cvars, name, value);
}

/** Registers a console command for a plugin. */
static int host_cmd_register(const MoTechHost *host, const char *name, MoTechCmdFn fn, void *user,
                             const char *help) {
    return motech_console_register(self_of(host)->console, name, fn, user, help);
}

/** Registers a command that only runs inside a tick. */
static int host_cmd_register_simulation(const MoTechHost *host, const char *name, MoTechCmdFn fn,
                                        void *user, const char *help) {
    MoTechConsole *console = self_of(host)->console;
    int rc = motech_console_register(console, name, fn, user, help);
    return rc == MOTECH_OK ? motech_console_mark_simulation(console, name) : rc;
}

/** Runs a console line for a plugin. */
static int host_cmd_exec(const MoTechHost *host, const char *line) {
    return motech_console_exec(self_of(host)->console, line);
}

/** Reads the clock for the picture. Inside a tick it fails the tick and gives no time. */
static double host_clock(const MoTechHost *host) {
    MoTechEngine *e = self_of(host);
    if (e->in_tick) {
        e->fault = MOTECH_ERR_CONTRACT;
        return (double)NAN;
    }
    return e->cfg.clock(e->cfg.clock_user);
}

/** The number of the running tick, or of the next one. */
static uint64_t host_tick(const MoTechHost *host) {
    return self_of(host)->ticks;
}

/** The table of the registered Pack plugin, or nullptr. */
static const MoTechPackApi *pack_api(const MoTechHost *host) {
    const MoTechPluginInfo *info = motech_plugin_find(self_of(host)->plugins, MOTECH_PLUGIN_PACK);
    /* a table that ends before its last callback is never read, so it serves no pack */
    bool whole = info && info->api_size >= MOTECH_TABLE_BYTES_THROUGH(MoTechPackApi, release);
    return whole ? (const MoTechPackApi *)info->api : nullptr;
}

/** True when the Pack plugin holds the path. */
static int host_pack_exists(const MoTechHost *host, const char *path) {
    const MoTechPackApi *api = pack_api(host);
    return api && api->exists ? api->exists(api->self, path) : 0;
}

/** Reads a file through the Pack plugin. */
static int host_pack_read(const MoTechHost *host, const char *path, void **data, size_t *size) {
    const MoTechPackApi *api = pack_api(host);
    if (!api || !api->read) {
        return MOTECH_ERR_NOT_FOUND;
    }
    return api->read(api->self, path, data, size);
}

/** Gives a read file back to the Pack plugin. */
static void host_pack_free(const MoTechHost *host, void *data) {
    const MoTechPackApi *api = pack_api(host);
    if (api && api->release) {
        api->release(api->self, data);
    }
}

/** Finds the registered plugin of a kind. */
static const MoTechPluginInfo *host_query_plugin(const MoTechHost *host, uint32_t kind) {
    return motech_plugin_find(self_of(host)->plugins, kind);
}

/** The fixed rate of the simulation. */
static MoTechTickRate host_tick_rate(const MoTechHost *host) {
    return self_of(host)->cfg.tick_rate;
}

/** Sends console output to the log sink. */
static void console_to_log(void *user, const char *text) {
    MoTechEngine *e = (MoTechEngine *)user;
    e->cfg.log(e->cfg.log_user, MOTECH_LOG_INFO, text);
}

/** Reads a console script through the Pack plugin. */
static int console_read(void *user, const char *path, char **text) {
    MoTechEngine *e = (MoTechEngine *)user;
    void *data = nullptr;
    size_t size = 0;
    int rc = host_pack_read(&e->host, path, &data, &size);
    if (rc == MOTECH_ERR_NOT_FOUND || rc == MOTECH_ERR_INVALID) {
        /* No pack file or no pack path: a written config lives under the config folder. */
        return motech_config_read_file(e->config, path, text);
    }
    if (rc != MOTECH_OK) {
        return rc;
    }
    char *copy = (char *)malloc(size + 1);
    if (!copy) {
        host_pack_free(&e->host, data);
        return MOTECH_ERR_NOMEM;
    }
    if (size > 0) {
        memcpy(copy, data, size); /* an empty file may come without a buffer */
    }
    copy[size] = 0;
    host_pack_free(&e->host, data);
    *text = copy;
    return MOTECH_OK;
}

/** Reads one or more decimal digits and moves the cursor past them. False on overflow. */
static bool read_digits(const char **cursor, uint64_t *out) {
    const char *at = *cursor;
    uint64_t value = 0;
    for (; *at >= '0' && *at <= '9'; at++) {
        uint64_t digit = (uint64_t)(*at - '0');
        if (value > (UINT64_MAX - digit) / DECIMAL_BASE) {
            return false;
        }
        value = value * DECIMAL_BASE + digit;
    }
    bool any = at != *cursor;
    *cursor = at;
    *out = value;
    return any;
}

/** Parses the cvar text "ticks/period_ns" and admits a valid rate only. */
static bool parse_rate(const char *text, MoTechTickRate *out) {
    MoTechTickRate rate = {0, 0};
    const char *at = text;
    if (!read_digits(&at, &rate.ticks) || *at != '/') {
        return false;
    }
    at++;
    if (!read_digits(&at, &rate.period_ns) || *at != 0 || !motech_tick_rate_valid(rate)) {
        return false;
    }
    *out = rate;
    return true;
}

/** Writes a rate as the cvar text. */
static int format_rate(MoTechTickRate rate, char text[RATE_TEXT_BYTES]) {
    return motech_text_format(text, RATE_TEXT_BYTES, "%" PRIu64 "/%" PRIu64, rate.ticks,
                              rate.period_ns);
}

/** Admits only the texts of a valid tick rate. */
static bool rate_validate(void *user, const char *value) {
    (void)user;
    MoTechTickRate rate;
    return parse_rate(value, &rate);
}

/** The one place the rate changes: restarts the tick origin and keeps the interpolation alpha. */
static void retime_loop(void *user, const MoTechCvar *cvar, const char *old_value) {
    (void)old_value;
    MoTechEngine *e = (MoTechEngine *)user;
    if (!parse_rate(cvar->string, &e->cfg.tick_rate)) {
        return; /* the validator admits valid texts only */
    }
    (void)motech_step_clock_retime(&e->loop, e->cfg.tick_rate); /* the parsed rate is valid */
    e->owed = 0.0;
    if (e->booted && e->mod->reconfigure) {
        e->mod->reconfigure(e->mod->self, e->cfg.tick_rate);
    }
}

int motech_engine_set_tick_rate(MoTechEngine *e, MoTechTickRate rate) {
    if (!e || !motech_tick_rate_valid(rate)) {
        return MOTECH_ERR_INVALID;
    }
    char text[RATE_TEXT_BYTES];
    int status = format_rate(rate, text);
    return status != MOTECH_OK
               ? status
               : motech_cvar_set_force(e->cvars, MOTECH_CVAR_ENGINE_TICK_RATE, text);
}

MoTechTickRate motech_engine_tick_rate(const MoTechEngine *e) {
    return e->cfg.tick_rate;
}

int motech_engine_reload(MoTechEngine *e) {
    if (!e || !e->booted) {
        return MOTECH_ERR_INVALID;
    }
    if (!e->mod->reload) {
        return MOTECH_ERR_UNSUPPORTED;
    }
    e->mod->reload(e->mod->self, &e->host);
    return MOTECH_OK;
}

uint64_t motech_engine_rng_seed(const MoTechEngine *e) {
    uint64_t seed = 0;
    /* The validator admits parseable seeds only, so this parse cannot fail. */
    (void)motech_rng_parse_seed(e->seed_cvar->string, &seed);
    return seed != 0 ? seed : e->boot_seed;
}

/** Logs the seed of the run, so it can be pinned, and seeds the game from it. */
static void start_rng(MoTechEngine *e) {
    char text[SEED_LOG_BYTES];
    uint64_t seed = motech_engine_rng_seed(e);
    motech_text_message(text, sizeof(text), "rng seed %" PRIu64, seed);
    host_log(&e->host, MOTECH_LOG_INFO, text);
    e->mod->reseed(e->mod->self, seed);
}

int motech_engine_show_boot_seed(MoTechEngine *e, uint64_t seed) {
    char text[SEED_LOG_BYTES];
    int status = motech_text_format(text, sizeof(text), "%" PRIu64, seed);
    if (status != MOTECH_OK) {
        return status;
    }
    e->boot_seed = seed;
    return motech_cvar_set_force(e->cvars, MOTECH_CVAR_ENGINE_BOOT_SEED, text);
}

int motech_engine_reset_rng(MoTechEngine *e) {
    if (!e || !e->booted) {
        return MOTECH_ERR_INVALID;
    }
    int rc = motech_tick_defer_command(e, RNG_RESET_COMMAND);
    if (rc != 1) {
        return rc;
    }
    e->mod->reseed(e->mod->self, motech_engine_rng_seed(e));
    return MOTECH_OK;
}

/** Admits only the seed texts that motech_rng_parse_seed reads. */
static bool seed_validate(void *user, const char *value) {
    (void)user;
    uint64_t seed = 0;
    return motech_rng_parse_seed(value, &seed) == MOTECH_OK;
}

/** Reseeds a booted game when g_rngSeed changes. A restore brings the numbers back itself. */
static void seed_changed(void *user, const MoTechCvar *cvar, const char *old_value) {
    (void)cvar;
    (void)old_value;
    MoTechEngine *e = (MoTechEngine *)user;
    if (e->booted && !e->restoring) {
        start_rng(e);
    }
}

/** The console command rng_reset: prints the status name when the reset is refused. */
static void cmd_rng_reset(MoTechConsole *con, void *user, int argc, const char *const *argv) {
    (void)argc;
    (void)argv;
    int rc = motech_engine_reset_rng((MoTechEngine *)user);
    if (rc != MOTECH_OK) {
        motech_console_print(con, motech_status_name(rc));
    }
}

/** Registers the seed cvar and the reset command of the deterministic RNG contract. */
static bool register_rng_seed(MoTechEngine *e) {
    e->seed_cvar = motech_cvar_register(e->cvars, MOTECH_CVAR_G_RNGSEED, RNG_SEED_DEFAULT,
                                        MOTECH_CVAR_ARCHIVE | MOTECH_CVAR_SIMULATION);
    bool ok = e->seed_cvar != nullptr &&
              motech_cvar_register(e->cvars, MOTECH_CVAR_ENGINE_BOOT_SEED, RNG_SEED_DEFAULT,
                                   MOTECH_CVAR_READONLY) != nullptr &&
              motech_cvar_set_validator(e->cvars, MOTECH_CVAR_G_RNGSEED, seed_validate, nullptr) ==
                  MOTECH_OK;
    ok = ok && motech_cvar_observe(e->cvars, MOTECH_CVAR_G_RNGSEED, seed_changed, e) == MOTECH_OK &&
         motech_console_register(e->console, RNG_RESET_COMMAND, cmd_rng_reset, e,
                                 "rng_reset restarts the game random sequences from g_rngSeed") ==
             MOTECH_OK;
    return ok && motech_console_mark_simulation(e->console, RNG_RESET_COMMAND) == MOTECH_OK;
}

/** Registers the live tick rate cvar: a set to it retimes the loop at once. */
static bool register_tick_rate(MoTechEngine *e) {
    char text[RATE_TEXT_BYTES];
    bool ok = format_rate(e->cfg.tick_rate, text) == MOTECH_OK &&
              motech_cvar_register(e->cvars, MOTECH_CVAR_ENGINE_TICK_RATE, text,
                                   MOTECH_CVAR_SIMULATION) != nullptr &&
              motech_cvar_set_validator(e->cvars, MOTECH_CVAR_ENGINE_TICK_RATE, rate_validate,
                                        nullptr) == MOTECH_OK;
    return ok &&
           motech_cvar_observe(e->cvars, MOTECH_CVAR_ENGINE_TICK_RATE, retime_loop, e) == MOTECH_OK;
}

/** True for the {0, 0} rate that selects the default. */
static bool rate_unset(MoTechTickRate rate) {
    return rate.ticks == 0 && rate.period_ns == 0;
}

/** Refuses a bad size prefix and a rate that is neither unset nor valid. */
static bool config_acceptable(const MoTechEngineConfig *config) {
    if (!config) {
        return true;
    }
    size_t required = MOTECH_TABLE_BYTES_THROUGH(MoTechEngineConfig, entropy_user);
    if (motech_table_check(&config->table, required) != MOTECH_OK) {
        return false;
    }
    return rate_unset(config->tick_rate) || motech_tick_rate_valid(config->tick_rate);
}

/** Every zero or nullptr field of the config selects its documented default. */
static void apply_defaults(MoTechEngine *e) {
    if (rate_unset(e->cfg.tick_rate)) {
        e->cfg.tick_rate = (MoTechTickRate){DEFAULT_TICKS, MOTECH_NS_PER_SECOND};
    }
    if (e->cfg.max_steps_per_frame == 0) {
        e->cfg.max_steps_per_frame = DEFAULT_MAX_STEPS;
    }
    if (!e->cfg.clock) {
        e->cfg.clock = system_clock;
    }
    if (!e->cfg.log) {
        e->cfg.log = stderr_log;
    }
    if (!e->cfg.fs) {
        e->cfg.fs = motech_fs_host();
    }
    if (!e->cfg.entropy) {
        e->cfg.entropy = system_entropy;
    }
}

/** Wires every service the engine lends to plugins. */
static void wire_host(MoTechEngine *e) {
    e->host.table = (MoTechTableHeader)MOTECH_TABLE_HEADER(MoTechHost);
    e->host.engine = e;
    e->host.log = host_log;
    e->host.cvar_register = host_cvar_register;
    e->host.cvar_set = host_cvar_set;
    e->host.cmd_register = host_cmd_register;
    e->host.cmd_exec = host_cmd_exec;
    e->host.clock = host_clock;
    e->host.pack_exists = host_pack_exists;
    e->host.pack_read = host_pack_read;
    e->host.pack_free = host_pack_free;
    e->host.query_plugin = host_query_plugin;
    e->host.tick_rate = host_tick_rate;
    e->host.cmd_register_simulation = host_cmd_register_simulation;
    e->host.tick = host_tick;
    e->host.emit = motech_tick_emit;
}

/** Sends every change to the simulation through the inputs of the next tick. */
static void wire_deferral(MoTechEngine *e) {
    motech_cvar_set_deferral(e->cvars, motech_tick_defer_cvar, e);
    motech_console_set_deferral(e->console, motech_tick_defer_command, e);
}

/** Creates the registries and the console and registers what the engine itself puts on them. */
static bool build_registries(MoTechEngine *e) {
    e->plugins = motech_plugin_registry_create();
    e->cvars = motech_cvar_registry_create();
    e->console = e->cvars ? motech_console_create(e->cvars) : nullptr;
    bool failed = !e->plugins || !e->cvars || !e->console;
    failed = failed || !register_tick_rate(e) || !register_rng_seed(e);
    return !failed && motech_tick_register_commands(e);
}

MoTechEngine *motech_engine_create(const MoTechEngineConfig *config) {
    if (!config_acceptable(config)) {
        return nullptr;
    }
    MoTechEngine *e = (MoTechEngine *)calloc(1, sizeof(MoTechEngine));
    if (!e) {
        return nullptr;
    }
    if (config) {
        e->cfg = *config;
    }
    apply_defaults(e);
    if (motech_step_clock_init(&e->loop, e->cfg.tick_rate) != MOTECH_OK) {
        free(e);
        return nullptr;
    }
    if (!build_registries(e)) {
        motech_engine_destroy(e);
        return nullptr;
    }
    /* the one draw from outside, where 0 is reserved for "draw entropy" */
    uint64_t entropy = e->cfg.entropy(e->cfg.entropy_user);
    if (motech_engine_show_boot_seed(e, entropy != 0 ? entropy : 1) != MOTECH_OK) {
        motech_engine_destroy(e);
        return nullptr;
    }
    motech_console_set_output(e->console, console_to_log, e);
    motech_console_set_reader(e->console, console_read, e);
    e->config = motech_config_create(e->console, e->cvars, e->cfg.config_dir);
    if (!e->config) {
        motech_engine_destroy(e);
        return nullptr;
    }
    motech_config_set_fs(e->config, e->cfg.fs);
    wire_host(e);
    wire_deferral(e);
    return e;
}

void motech_engine_destroy(MoTechEngine *e) {
    if (!e) {
        return;
    }
    motech_engine_shutdown(e);
    motech_config_destroy(e->config);
    motech_console_destroy(e->console);
    motech_cvar_registry_destroy(e->cvars);
    motech_plugin_registry_destroy(e->plugins);
    free(e);
}

const MoTechHost *motech_engine_host(const MoTechEngine *e) {
    return &e->host;
}

MoTechPluginRegistry *motech_engine_plugins(MoTechEngine *e) {
    return e->plugins;
}

MoTechCvarRegistry *motech_engine_cvars(MoTechEngine *e) {
    return e->cvars;
}

MoTechConsole *motech_engine_console(MoTechEngine *e) {
    return e->console;
}

MoTechConfig *motech_engine_config(MoTechEngine *e) {
    return e->config;
}

const MoTechFs *motech_engine_fs(const MoTechEngine *e) {
    /* motech_engine_create replaced a null table with the real disk. */
    return (MOTECH_NONNULL(const MoTechFs *))e->cfg.fs;
}

int motech_engine_register_plugin(MoTechEngine *e, const MoTechPluginInfo *info) {
    return e ? motech_plugin_register(e->plugins, info) : MOTECH_ERR_INVALID;
}

/** Keeps and logs why a call failed and returns its status. */
static int refuse(MoTechEngine *e, int status, const char *what) {
    motech_text_message(e->error, sizeof(e->error), "%s: %s", motech_status_name(status), what);
    e->cfg.log(e->cfg.log_user, MOTECH_LOG_ERROR, e->error);
    return status;
}

/** True when the services that belong to a tick are wired. */
static bool tick_services_complete(const MoTechHost *h) {
    bool timed = h->tick_rate && h->cmd_register_simulation;
    return timed && h->tick && h->emit;
}

/** True when the services that read the mounted pack are wired. */
static bool pack_services_complete(const MoTechHost *h) {
    return h->pack_exists && h->pack_read && h->pack_free;
}

/** Every host service a plugin may call must be wired. */
static bool host_complete(const MoTechHost *h) {
    bool ok = h->table.abi_version == MOTECH_ABI_VERSION && h->table.struct_size == sizeof(*h);
    ok = ok && h->engine && h->log;
    ok = ok && h->cvar_register && h->cvar_set;
    ok = ok && h->cmd_register && h->cmd_exec;
    ok = ok && h->clock && pack_services_complete(h);
    return ok && h->query_plugin && tick_services_complete(h);
}

/** Refuses a boot when a part of the engine itself is missing. */
static int check_core(MoTechEngine *e) {
    if (!e->console) {
        return refuse(e, MOTECH_ERR_CONSOLE, "the console is demanded and missing");
    }
    if (!motech_console_is_complete(e->console)) {
        return refuse(e, MOTECH_ERR_CONSOLE, "a built in console command is missing");
    }
    if (!e->config || !motech_config_is_complete(e->console)) {
        return refuse(e, MOTECH_ERR_CONSOLE, "a config command is missing");
    }
    if (!e->plugins || !e->cvars) {
        return refuse(e, MOTECH_ERR_CONTRACT, "plugin or cvar registry missing");
    }
    if (!e->cfg.clock || !e->cfg.log || !host_complete(&e->host)) {
        return refuse(e, MOTECH_ERR_CONTRACT, "host services incomplete");
    }
    return MOTECH_OK;
}

/** Names the first callback of the tick state that a GameMod leaves out, or nullptr. */
static const char *missing_state_callback(const MoTechGameModApi *mod) {
    if (!mod->reseed) {
        return "GameMod callback reseed is missing";
    }
    if (!mod->state) {
        return "GameMod callback state is missing";
    }
    return mod->on_event ? nullptr : "GameMod callback on_event is missing";
}

/** Names the first mandatory callback a GameMod leaves out, or nullptr. */
static const char *missing_callback(const MoTechGameModApi *mod) {
    if (!mod->init) {
        return "GameMod callback init is missing";
    }
    if (!mod->shutdown) {
        return "GameMod callback shutdown is missing";
    }
    if (!mod->tick) {
        return "GameMod callback tick is missing";
    }
    if (!mod->render) {
        return "GameMod callback render is missing";
    }
    if (!mod->on_input) {
        return "GameMod callback on_input is missing";
    }
    return missing_state_callback(mod);
}

/** Checks the sizes of the GameMod table before any callback of it is read. */
static int check_gamemod(MoTechEngine *e, const MoTechPluginInfo *info) {
    size_t required = MOTECH_TABLE_BYTES_THROUGH(MoTechGameModApi, on_event);
    if (info->api_size < required) {
        return refuse(e, MOTECH_ERR_CONTRACT, "GameMod api_size is short");
    }
    const MoTechGameModApi *mod = (const MoTechGameModApi *)info->api;
    int rc = motech_table_check(&mod->table, required);
    if (rc != MOTECH_OK) {
        return refuse(e, rc, "GameMod table is incompatible or short");
    }
    const char *missing = missing_callback(mod);
    return missing ? refuse(e, MOTECH_ERR_CONTRACT, missing) : MOTECH_OK;
}

/**
 * Applies the saved cvars and binds before the GameMod registers its own. No file is a first start.
 * A file that cannot be read refuses the boot, so a later save never replaces it with defaults.
 */
static int load_saved_config(MoTechEngine *e) {
    if (!e->cfg.config_dir) {
        return MOTECH_OK;
    }
    char *text = nullptr;
    int rc = motech_config_read_file(e->config, "config.cfg", &text);
    if (rc == MOTECH_ERR_NOT_FOUND) {
        return MOTECH_OK;
    }
    if (rc != MOTECH_OK) {
        return refuse(e, rc, "config.cfg of the config folder cannot be read");
    }
    rc = motech_config_load_text(e->config, text);
    free(text);
    if (rc != MOTECH_OK) {
        host_log(&e->host, MOTECH_LOG_WARN, "a statement of config.cfg failed, the others ran");
    }
    return MOTECH_OK;
}

/** Starts the loop of a GameMod whose init passed, or refuses its state parts. */
static int start_game(MoTechEngine *e, const MoTechGameModApi *mod) {
    e->mod = mod;
    MoTechStateSet set;
    int rc = motech_tick_collect_state(e, &set);
    if (rc != MOTECH_OK) {
        mod->shutdown(mod->self);
        e->mod = nullptr;
        return refuse(e, rc, "the state parts of the GameMod are bad");
    }
    e->booted = true;
    e->paused = false;
    (void)motech_step_clock_init(&e->loop, e->cfg.tick_rate); /* the rate is valid */
    e->ticks = 0;
    e->have_time = false;
    e->owed = 0.0;
    e->queued = 0;
    e->pending = 0;
    motech_engine_forget_events(e);
    start_rng(e);
    return MOTECH_OK;
}

int motech_engine_boot(MoTechEngine *e) {
    if (!e) {
        return MOTECH_ERR_INVALID;
    }
    if (e->booted) {
        return MOTECH_ERR_EXISTS;
    }
    e->error[0] = 0;
    int rc = check_core(e);
    if (rc != MOTECH_OK) {
        return rc;
    }
    const MoTechPluginInfo *info = motech_plugin_find(e->plugins, MOTECH_PLUGIN_GAMEMOD);
    if (!info) {
        return refuse(e, MOTECH_ERR_NOT_FOUND, "no GameMod registered");
    }
    rc = check_gamemod(e, info);
    if (rc != MOTECH_OK) {
        return rc;
    }
    const MoTechGameModApi *mod = (const MoTechGameModApi *)info->api;
    rc = load_saved_config(e);
    if (rc != MOTECH_OK) {
        return rc;
    }
    rc = mod->init(mod->self, &e->host);
    if (rc != MOTECH_OK) {
        return refuse(e, rc, "GameMod init failed");
    }
    return start_game(e, mod);
}

const char *motech_engine_contract_error(const MoTechEngine *e) {
    return e ? e->error : "";
}

void motech_engine_shutdown(MoTechEngine *e) {
    if (e && e->booted) {
        e->mod->shutdown(e->mod->self);
        e->booted = false;
        e->mod = nullptr;
    }
}

/** Runs the ticks that are due. Past the step cap the surplus time is dropped. A tick that fails
 * ends the run with its status. */
static int run_due_ticks(MoTechEngine *e) {
    uint32_t steps = 0;
    /* a tick is taken before its callback, so a rate change inside it keeps the right alpha */
    while (steps < e->cfg.max_steps_per_frame && motech_step_clock_take(&e->loop)) {
        int rc = motech_tick_run_queued(e);
        if (rc != MOTECH_OK) {
            return rc;
        }
        steps++;
    }
    (void)motech_step_clock_drop(&e->loop);
    return (int)steps;
}

/** Draws the picture and records the frame in the timing ring of the caller. */
static void draw_frame(MoTechEngine *e, double dt, int steps) {
    const double alpha = motech_engine_alpha(e);
    MOTECH_PROFILE_BEGIN(render_zone, "Frame Render", MOTECH_PROFILE_TAG_RENDER,
                         MOTECH_PROFILE_CPU);
    e->mod->render(e->mod->self, alpha);
    MOTECH_PROFILE_END(render_zone);
    MOTECH_PROFILE_FRAME_END();
    if (e->frames != nullptr) {
        /* dt and alpha are in range, so the ring takes the frame */
        (void)motech_frame_ring_push(e->frames, dt, (uint32_t)steps, alpha);
    }
}

/** Advances the loop by dt and records the frame under the time that was measured for it. */
static int advance_frame(MoTechEngine *e, double dt, double measured) {
    bool busy = !e || !e->booted || e->in_tick;
    if (busy || !(dt >= 0.0) || dt > DBL_MAX) {
        return MOTECH_ERR_INVALID;
    }
    int steps = 0;
    if (!e->paused) {
        int rc = motech_step_clock_add(&e->loop, dt);
        steps = rc == MOTECH_OK ? run_due_ticks(e) : rc;
    }
    if (steps < 0) {
        return steps;
    }
    draw_frame(e, measured, steps);
    return steps;
}

int motech_engine_advance(MoTechEngine *e, double dt) {
    return advance_frame(e, dt, dt);
}

void motech_engine_set_frame_ring(MoTechEngine *e, MoTechFrameRing *ring) {
    if (e != nullptr) {
        e->frames = ring;
    }
}

/** The cadence period that a measured frame stands for, or 0 when it stands for none. */
static double cadence_period(double measured, double tick) {
    for (size_t i = 0; i < sizeof(CADENCE_TICKS) / sizeof(CADENCE_TICKS[0]); i++) {
        const double period = CADENCE_TICKS[i] * tick;
        if (fabs(measured - period) <= fmin(SNAP_SECONDS, period * SNAP_PART)) {
            return period;
        }
    }
    return 0.0;
}

/**
 * The time of a snapped frame, moved out of the deadband of a tick boundary and never across it: an
 * end just past a boundary lands on it and an end just short of one stays a whole band short. The
 * frame runs the same ticks, and rounding can no longer move one into the next frame.
 */
static double settle_phase(const MoTechStepClock *loop, double dt, double tick) {
    const double held = (double)loop->elapsed_ns + loop->sub_ns;
    const double end = held + dt * (double)MOTECH_NS_PER_SECOND;
    const double band = fmin(DEADBAND_SECONDS, tick * DEADBAND_PART) * (double)MOTECH_NS_PER_SECOND;
    const uint64_t before = motech_tick_rate_tick_at(loop->rate, (uint64_t)end);
    for (uint64_t at = before; at <= before + 1; at++) {
        const uint64_t start = motech_tick_rate_time_ns(loop->rate, at);
        const double boundary = (double)start;
        if (fabs(end - boundary) <= band) {
            /* a tick is due from 1 ns before its boundary */
            const double settled = end + 1.0 >= boundary ? boundary : boundary - band;
            return (settled - held) * SECONDS_PER_NANOSECOND;
        }
    }
    return dt;
}

/**
 * The time that the loop gets for a measured frame. A frame near a cadence period counts as exactly
 * that period, so the jitter of a wake up never makes a frame of two ticks or of none. The
 * difference is held and paid once it reaches a whole tick, so the loop keeps to the clock. Any
 * other frame passes as measured.
 */
static double pace_frame(MoTechEngine *e, double measured) {
    const double tick = motech_engine_fixed_dt(e);
    const double period = cadence_period(measured, tick);
    if (e->paused || period == 0.0) {
        return measured;
    }
    e->owed += measured - period;
    const double dt =
        fabs(e->owed) >= tick ? fmax(0.0, period + e->owed) : settle_phase(&e->loop, period, tick);
    e->owed -= dt - period;
    return dt;
}

int motech_engine_frame(MoTechEngine *e) {
    if (!e) {
        return MOTECH_ERR_INVALID;
    }
    double now = e->cfg.clock(e->cfg.clock_user);
    double dt = e->have_time ? now - e->last_time : 0.0;
    e->last_time = now;
    e->have_time = true;
    const double measured = dt < 0.0 ? 0.0 : dt;
    return advance_frame(e, pace_frame(e, measured), measured);
}

/** Hands an event to the picture now and to the simulation in the next tick. */
static void pass_event(MoTechEngine *e, const MoTechInputEvent *event) {
    if (e->mod->on_view_input) {
        e->mod->on_view_input(e->mod->self, event);
    }
    (void)motech_tick_queue_event(e, event); /* the caller left room for one input */
}

int motech_engine_pump_input(MoTechEngine *e) {
    if (!e || !e->booted) {
        return MOTECH_ERR_INVALID;
    }
    const MoTechPluginInfo *info = motech_plugin_find(e->plugins, MOTECH_PLUGIN_INPUT);
    if (!info) {
        return 0;
    }
    if (info->api_size < MOTECH_TABLE_BYTES_THROUGH(MoTechInputApi, poll)) {
        return MOTECH_ERR_CONTRACT;
    }
    const MoTechInputApi *api = (const MoTechInputApi *)info->api;
    MoTechInputEvent event;
    int count = 0;
    while (api->poll && e->queued < MOTECH_TICK_ENTRIES_MAX && api->poll(api->self, &event) == 1) {
        if (!motech_console_handle_input(e->console, &event) &&
            !motech_config_handle_input(e->config, &event)) {
            pass_event(e, &event);
        }
        count++;
    }
    return count;
}

double motech_engine_fixed_dt(const MoTechEngine *e) {
    return (double)e->cfg.tick_rate.period_ns / (double)e->cfg.tick_rate.ticks /
           (double)MOTECH_NS_PER_SECOND;
}

double motech_engine_alpha(const MoTechEngine *e) {
    return motech_step_clock_alpha(&e->loop);
}

uint64_t motech_engine_tick_count(const MoTechEngine *e) {
    return e->ticks;
}
