/* motech:cartridge-boundary
 * The default simulation rate below is the one declared rate constant of the engine. */
#include "motech/engine.h"

#include <inttypes.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "motech/pack.h"

/* The default rate: DEFAULT_TICKS fixed steps in every second. */
constexpr uint64_t DEFAULT_TICKS = 60;
constexpr uint32_t DEFAULT_MAX_STEPS = 8;
/* A tick runs when the held time is this close to its start, which absorbs float frame times. */
constexpr uint64_t SLACK_NS = 1;
/* Longest time one advance adds. The step cap drops all of it far earlier. */
constexpr double MAX_ADVANCE_SECONDS = 1e9;
constexpr uint64_t DECIMAL_BASE = 10;
constexpr size_t RATE_TEXT_BYTES = 48;
#define RNG_SEED_DEFAULT "0"
#define RNG_RESET_COMMAND "rng_reset"
constexpr unsigned SEED_WORD_BITS = 32;
constexpr size_t SEED_LOG_BYTES = 48;

struct MoTechEngine {
    MoTechEngineConfig cfg;
    MoTechHost host;
    MoTechPluginRegistry *plugins;
    MoTechCvarRegistry *cvars;
    MoTechConsole *console;
    MoTechConfig *config;
    uint64_t elapsed_ns;   /* simulated time since the tick origin */
    double sub_ns;         /* the part of a nanosecond not yet in elapsed_ns */
    uint64_t origin_steps; /* ticks consumed since the tick origin */
    double last_time;
    bool have_time;
    uint64_t ticks;
    uint64_t boot_seed; /* entropy drawn at creation, used while g_rngSeed is 0 */
    bool booted;
    const MoTechGameModApi *mod;
    char error[160];
};

/** Reads the monotonic clock, which a change of the wall clock never moves. */
static double system_clock(void *user) {
    (void)user;
    struct timespec ts = {0, 0};
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
        abort(); /* the header promises a monotonic clock, so no other one stands in */
    }
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}

/** No portable entropy device exists in ISO C: mix the wall clock with an address. */
static uint64_t system_entropy(void *user) {
    struct timespec ts = {0, 0};
    (void)clock_gettime(CLOCK_REALTIME, &ts);
    MoTechRng mixer;
    motech_rng_seed(&mixer,
                    (uint64_t)ts.tv_sec ^ ((uint64_t)ts.tv_nsec << SEED_WORD_BITS) ^
                        (uint64_t)(uintptr_t)user,
                    0);
    uint64_t high = motech_rng_next_u32(&mixer);
    uint64_t low = motech_rng_next_u32(&mixer);
    return (high << SEED_WORD_BITS) | low;
}

static void stderr_log(void *user, int level, const char *message) {
    static const char *const names[] = {"debug", "info", "warn", "error"};
    (void)user;
    if (level < 0 || level > MOTECH_LOG_ERROR) {
        level = MOTECH_LOG_ERROR;
    }
    (void)fprintf(stderr, "[%s] %s\n", names[level], message);
}

static MoTechEngine *self_of(const MoTechHost *host) {
    return (MoTechEngine *)host->engine;
}

static void host_log(const MoTechHost *host, int level, const char *message) {
    MoTechEngine *e = self_of(host);
    const char *text = message ? message : "";
    motech_console_log(e->console, text);
    e->cfg.log(e->cfg.log_user, level, text);
}

static const MoTechCvar *host_cvar_register(const MoTechHost *host, const char *name,
                                            const char *def, uint32_t flags) {
    return motech_cvar_register(self_of(host)->cvars, name, def, flags);
}

static int host_cvar_set(const MoTechHost *host, const char *name, const char *value) {
    return motech_cvar_set(self_of(host)->cvars, name, value);
}

static int host_cmd_register(const MoTechHost *host, const char *name, MoTechCmdFn fn, void *user,
                             const char *help) {
    return motech_console_register(self_of(host)->console, name, fn, user, help);
}

static int host_cmd_exec(const MoTechHost *host, const char *line) {
    return motech_console_exec(self_of(host)->console, line);
}

static double host_clock(const MoTechHost *host) {
    MoTechEngine *e = self_of(host);
    return e->cfg.clock(e->cfg.clock_user);
}

static const MoTechPackApi *pack_api(const MoTechHost *host) {
    const MoTechPluginInfo *info = motech_plugin_find(self_of(host)->plugins, MOTECH_PLUGIN_PACK);
    return info ? (const MoTechPackApi *)info->api : nullptr;
}

static int host_pack_exists(const MoTechHost *host, const char *path) {
    const MoTechPackApi *api = pack_api(host);
    return api && api->exists ? api->exists(api->self, path) : 0;
}

static int host_pack_read(const MoTechHost *host, const char *path, void **data, size_t *size) {
    const MoTechPackApi *api = pack_api(host);
    if (!api || !api->read) {
        return MOTECH_ERR_NOT_FOUND;
    }
    return api->read(api->self, path, data, size);
}

static void host_pack_free(const MoTechHost *host, void *data) {
    const MoTechPackApi *api = pack_api(host);
    if (api && api->release) {
        api->release(api->self, data);
    }
}

static const MoTechPluginInfo *host_query_plugin(const MoTechHost *host, uint32_t kind) {
    return motech_plugin_find(self_of(host)->plugins, kind);
}

static MoTechTickRate host_tick_rate(const MoTechHost *host) {
    return self_of(host)->cfg.tick_rate;
}

static void console_to_log(void *user, const char *text) {
    MoTechEngine *e = (MoTechEngine *)user;
    e->cfg.log(e->cfg.log_user, MOTECH_LOG_INFO, text);
}

/* Console exec reads scripts through the Pack plugin. */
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
    memcpy(copy, data, size);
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
static void format_rate(MoTechTickRate rate, char text[RATE_TEXT_BYTES]) {
    (void)snprintf(text, RATE_TEXT_BYTES, "%" PRIu64 "/%" PRIu64, rate.ticks, rate.period_ns);
}

/** Admits only the texts of a valid tick rate. */
static bool rate_validate(void *user, const char *value) {
    (void)user;
    MoTechTickRate rate;
    return parse_rate(value, &rate);
}

/** The start of a tick, in nanoseconds since the tick origin. */
static uint64_t tick_start(const MoTechEngine *e, uint64_t step) {
    return motech_tick_rate_time_ns(e->cfg.tick_rate, step);
}

/** The one place the rate changes: restarts the tick origin and keeps the interpolation alpha. */
static void retime_loop(void *user, const MoTechCvar *cvar, const char *old_value) {
    (void)old_value;
    MoTechEngine *e = (MoTechEngine *)user;
    double alpha = motech_engine_alpha(e);
    if (!parse_rate(cvar->string, &e->cfg.tick_rate)) {
        return; /* the validator admits valid texts only */
    }
    e->origin_steps = 0;
    uint64_t tick_ns = tick_start(e, 1);
    double held = alpha * (double)tick_ns;
    double whole = floor(held);
    e->elapsed_ns = (uint64_t)whole;
    e->sub_ns = held - whole;
    if (e->booted && e->mod->reconfigure) {
        e->mod->reconfigure(e->mod->self, e->cfg.tick_rate);
    }
}

int motech_engine_set_tick_rate(MoTechEngine *e, MoTechTickRate rate) {
    if (!e || !motech_tick_rate_valid(rate)) {
        return MOTECH_ERR_INVALID;
    }
    char text[RATE_TEXT_BYTES];
    format_rate(rate, text);
    return motech_cvar_set_force(e->cvars, MOTECH_CVAR_ENGINE_TICK_RATE, text);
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
    const MoTechCvar *cvar = motech_cvar_find(e->cvars, MOTECH_CVAR_G_RNGSEED);
    uint64_t seed = 0;
    /* The validator admits parseable seeds only, so this parse cannot fail. */
    (void)motech_rng_parse_seed(cvar->string, &seed);
    return seed != 0 ? seed : e->boot_seed;
}

/** Logs the seed of the run, so it can be pinned, and seeds the game from it. */
static void start_rng(MoTechEngine *e) {
    char text[SEED_LOG_BYTES];
    uint64_t seed = motech_engine_rng_seed(e);
    (void)snprintf(text, sizeof(text), "rng seed %" PRIu64, seed);
    host_log(&e->host, MOTECH_LOG_INFO, text);
    e->mod->reseed(e->mod->self, seed);
}

int motech_engine_reset_rng(MoTechEngine *e) {
    if (!e || !e->booted) {
        return MOTECH_ERR_INVALID;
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

/** Reseeds a booted game at once when g_rngSeed changes. */
static void seed_changed(void *user, const MoTechCvar *cvar, const char *old_value) {
    (void)cvar;
    (void)old_value;
    MoTechEngine *e = (MoTechEngine *)user;
    if (e->booted) {
        e->mod->reseed(e->mod->self, motech_engine_rng_seed(e));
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
    return motech_cvar_register(e->cvars, MOTECH_CVAR_G_RNGSEED, RNG_SEED_DEFAULT,
                                MOTECH_CVAR_ARCHIVE) != nullptr &&
           motech_cvar_set_validator(e->cvars, MOTECH_CVAR_G_RNGSEED, seed_validate, nullptr) ==
               MOTECH_OK &&
           motech_cvar_observe(e->cvars, MOTECH_CVAR_G_RNGSEED, seed_changed, e) == MOTECH_OK &&
           motech_console_register(e->console, RNG_RESET_COMMAND, cmd_rng_reset, e,
                                   "rng_reset restarts the game random sequences from g_rngSeed") ==
               MOTECH_OK;
}

/** Registers the live tick rate cvar: a set to it retimes the loop at once. */
static bool register_tick_rate(MoTechEngine *e) {
    char text[RATE_TEXT_BYTES];
    format_rate(e->cfg.tick_rate, text);
    return motech_cvar_register(e->cvars, MOTECH_CVAR_ENGINE_TICK_RATE, text, 0) != nullptr &&
           motech_cvar_set_validator(e->cvars, MOTECH_CVAR_ENGINE_TICK_RATE, rate_validate,
                                     nullptr) == MOTECH_OK &&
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
    return motech_table_check(&config->table, required) == MOTECH_OK &&
           (rate_unset(config->tick_rate) || motech_tick_rate_valid(config->tick_rate));
}

/* Every zero or nullptr field of the config selects its documented default. */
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
        e->cfg.fs = motech_fs_posix();
    }
    if (!e->cfg.entropy) {
        e->cfg.entropy = system_entropy;
        e->cfg.entropy_user = e;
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
    uint64_t entropy = e->cfg.entropy(e->cfg.entropy_user);
    e->boot_seed = entropy != 0 ? entropy : 1; /* 0 is reserved for "draw entropy" */
    e->plugins = motech_plugin_registry_create();
    e->cvars = motech_cvar_registry_create();
    e->console = e->cvars ? motech_console_create(e->cvars) : nullptr;
    if (!e->plugins || !e->cvars || !e->console || !register_tick_rate(e) ||
        !register_rng_seed(e)) {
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
    return e->cfg.fs;
}

int motech_engine_register_plugin(MoTechEngine *e, const MoTechPluginInfo *info) {
    return e ? motech_plugin_register(e->plugins, info) : MOTECH_ERR_INVALID;
}

static int refuse(MoTechEngine *e, int status, const char *what) {
    (void)snprintf(e->error, sizeof(e->error), "%s: %s", motech_status_name(status), what);
    e->cfg.log(e->cfg.log_user, MOTECH_LOG_ERROR, e->error);
    return status;
}

/* Every host service a plugin may call must be wired. */
static bool host_complete(const MoTechHost *h) {
    return h->table.abi_version == MOTECH_ABI_VERSION && h->table.struct_size == sizeof(*h) &&
           h->engine && h->log && h->cvar_register && h->cvar_set && h->cmd_register &&
           h->cmd_exec && h->clock && h->pack_exists && h->pack_read && h->pack_free &&
           h->query_plugin && h->tick_rate;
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
    return mod->reseed ? nullptr : "GameMod callback reseed is missing";
}

/** Checks the sizes of the GameMod table before any callback of it is read. */
static int check_gamemod(MoTechEngine *e, const MoTechPluginInfo *info) {
    size_t required = MOTECH_TABLE_BYTES_THROUGH(MoTechGameModApi, reseed);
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
    e->mod = mod;
    e->booted = true;
    e->elapsed_ns = 0;
    e->sub_ns = 0.0;
    e->origin_steps = 0;
    e->ticks = 0;
    e->have_time = false;
    start_rng(e);
    return MOTECH_OK;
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

/** Adds frame time, carrying the part below a nanosecond so no time is lost. */
static void hold_time(MoTechEngine *e, double dt) {
    double seconds = dt > MAX_ADVANCE_SECONDS ? MAX_ADVANCE_SECONDS : dt;
    double held = seconds * (double)MOTECH_NS_PER_SECOND + e->sub_ns;
    double whole = floor(held);
    e->elapsed_ns += (uint64_t)whole;
    e->sub_ns = held - whole;
}

/** Runs the ticks that are due. Past the step cap the surplus time is dropped. */
static int run_due_ticks(MoTechEngine *e) {
    uint32_t steps = 0;
    while (e->elapsed_ns + SLACK_NS >= tick_start(e, e->origin_steps + 1)) {
        if (steps >= e->cfg.max_steps_per_frame) {
            e->elapsed_ns = tick_start(e, e->origin_steps);
            e->sub_ns = 0.0;
            break;
        }
        /* consumed before the callback, so a rate change inside it keeps the right alpha */
        e->origin_steps++;
        e->mod->tick(e->mod->self, motech_engine_fixed_dt(e));
        e->ticks++;
        steps++;
    }
    return (int)steps;
}

int motech_engine_advance(MoTechEngine *e, double dt) {
    if (!e || !e->booted) {
        return MOTECH_ERR_INVALID;
    }
    if (!(dt >= 0.0) || isinf(dt)) {
        return MOTECH_ERR_INVALID;
    }
    hold_time(e, dt);
    int steps = run_due_ticks(e);
    e->mod->render(e->mod->self, motech_engine_alpha(e));
    return steps;
}

int motech_engine_frame(MoTechEngine *e) {
    if (!e) {
        return MOTECH_ERR_INVALID;
    }
    double now = e->cfg.clock(e->cfg.clock_user);
    double dt = e->have_time ? now - e->last_time : 0.0;
    e->last_time = now;
    e->have_time = true;
    return motech_engine_advance(e, dt < 0.0 ? 0.0 : dt);
}

int motech_engine_pump_input(MoTechEngine *e) {
    if (!e || !e->booted) {
        return MOTECH_ERR_INVALID;
    }
    const MoTechPluginInfo *info = motech_plugin_find(e->plugins, MOTECH_PLUGIN_INPUT);
    if (!info) {
        return 0;
    }
    const MoTechInputApi *api = (const MoTechInputApi *)info->api;
    MoTechInputEvent event;
    int count = 0;
    while (api->poll && api->poll(api->self, &event) == 1) {
        if (!motech_console_handle_input(e->console, &event) &&
            !motech_config_handle_input(e->config, &event)) {
            e->mod->on_input(e->mod->self, &event);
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
    uint64_t start = tick_start(e, e->origin_steps);
    if (e->elapsed_ns < start) {
        return 0.0;
    }
    uint64_t length = tick_start(e, e->origin_steps + 1) - start;
    double a = ((double)(e->elapsed_ns - start) + e->sub_ns) / (double)length;
    return a > 1.0 ? 1.0 : a;
}

uint64_t motech_engine_tick_count(const MoTechEngine *e) {
    return e->ticks;
}
