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

constexpr double DEFAULT_HZ = 60.0;
constexpr uint32_t DEFAULT_MAX_STEPS = 8;
constexpr double EPSILON = 1e-9;
constexpr double MIN_HZ = 1.0;
constexpr double MAX_HZ = 1000.0;
#define FIXED_HZ_CVAR "engine.fixed_hz"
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
    double fixed_dt;
    double accumulator;
    double last_time;
    bool have_time;
    uint64_t ticks;
    uint64_t boot_seed; /* entropy drawn at creation, used while g_rngSeed is 0 */
    bool booted;
    bool syncing; /* the engine itself is writing the fixed_hz cvar */
    const MoTechGameModApi *mod;
    char error[160];
};

static double system_clock(void *user) {
    (void)user;
    struct timespec ts = {0, 0};
    (void)timespec_get(&ts, TIME_UTC);
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}

/** No portable entropy device exists in ISO C: mix the wall clock with an address. */
static uint64_t system_entropy(void *user) {
    struct timespec ts = {0, 0};
    (void)timespec_get(&ts, TIME_UTC);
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
    if (rc != MOTECH_OK) {
        /* Not in the pack: a written config lives under the config folder. */
        return e->config ? motech_config_read_file(e->config, path, text) : rc;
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

static bool hz_ok(double hz) {
    return isfinite(hz) && hz >= MIN_HZ && hz <= MAX_HZ;
}

static bool hz_validate(void *user, const char *value) {
    (void)user;
    char *end = nullptr;
    double hz = strtod(value, &end);
    return end != value && *end == 0 && hz_ok(hz);
}

static void apply_hz(MoTechEngine *e, double hz) {
    double alpha = motech_engine_alpha(e);
    e->cfg.fixed_hz = hz;
    e->fixed_dt = 1.0 / hz;
    e->accumulator = alpha * e->fixed_dt; /* the interpolation alpha survives the change */
    if (e->booted && e->mod->reconfigure) {
        e->mod->reconfigure(e->mod->self, hz);
    }
}

static void hz_changed(void *user, const MoTechCvar *cvar, const char *old_value) {
    (void)old_value;
    MoTechEngine *e = (MoTechEngine *)user;
    if (!e->syncing) {
        apply_hz(e, strtod(cvar->string, nullptr));
    }
}

int motech_engine_set_fixed_hz(MoTechEngine *e, double hz) {
    if (!e || !hz_ok(hz)) {
        return MOTECH_ERR_INVALID;
    }
    char text[32];
    (void)snprintf(text, sizeof(text), "%.9g", hz);
    e->syncing = true;
    int rc = motech_cvar_set_force(e->cvars, FIXED_HZ_CVAR, text);
    e->syncing = false;
    if (rc != MOTECH_OK) {
        return rc;
    }
    apply_hz(e, hz);
    return MOTECH_OK;
}

double motech_engine_fixed_hz(const MoTechEngine *e) {
    return e->cfg.fixed_hz;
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
    if (e->mod->reseed) {
        e->mod->reseed(e->mod->self, seed);
    }
}

int motech_engine_reset_rng(MoTechEngine *e) {
    if (!e || !e->booted) {
        return MOTECH_ERR_INVALID;
    }
    if (!e->mod->reseed) {
        return MOTECH_ERR_UNSUPPORTED;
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
    if (e->booted && e->mod->reseed) {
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

/* Registers the live fixed rate cvar: a set to it retimes the loop at once. */
static bool register_fixed_hz(MoTechEngine *e) {
    char text[32];
    (void)snprintf(text, sizeof(text), "%.9g", e->cfg.fixed_hz);
    return motech_cvar_register(e->cvars, FIXED_HZ_CVAR, text, 0) != nullptr &&
           motech_cvar_set_validator(e->cvars, FIXED_HZ_CVAR, hz_validate, nullptr) == MOTECH_OK &&
           motech_cvar_observe(e->cvars, FIXED_HZ_CVAR, hz_changed, e) == MOTECH_OK;
}

/** Every zero or nullptr field of the config selects its documented default. */
static void apply_defaults(MoTechEngine *e) {
    if (!(e->cfg.fixed_hz > 0.0)) {
        e->cfg.fixed_hz = DEFAULT_HZ;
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

MoTechEngine *motech_engine_create(const MoTechEngineConfig *config) {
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
    e->fixed_dt = 1.0 / e->cfg.fixed_hz;
    e->plugins = motech_plugin_registry_create();
    e->cvars = motech_cvar_registry_create();
    e->console = e->cvars ? motech_console_create(e->cvars) : nullptr;
    if (!e->plugins || !e->cvars || !e->console || !register_fixed_hz(e) || !register_rng_seed(e)) {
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
    e->host.abi_version = MOTECH_ABI_VERSION;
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
    return h->abi_version == MOTECH_ABI_VERSION && h->engine && h->log && h->cvar_register &&
           h->cvar_set && h->cmd_register && h->cmd_exec && h->clock && h->pack_exists &&
           h->pack_read && h->pack_free && h->query_plugin;
}

int motech_engine_boot(MoTechEngine *e) {
    if (!e) {
        return MOTECH_ERR_INVALID;
    }
    if (e->booted) {
        return MOTECH_ERR_EXISTS;
    }
    e->error[0] = 0;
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
    const MoTechPluginInfo *info = motech_plugin_find(e->plugins, MOTECH_PLUGIN_GAMEMOD);
    if (!info) {
        return refuse(e, MOTECH_ERR_NOT_FOUND, "no GameMod registered");
    }
    if (!motech_abi_compatible(MOTECH_ABI_VERSION, info->abi_version)) {
        return refuse(e, MOTECH_ERR_VERSION, "GameMod ABI is incompatible");
    }
    const MoTechGameModApi *mod = (const MoTechGameModApi *)info->api;
    if (!mod) {
        return refuse(e, MOTECH_ERR_CONTRACT, "GameMod has no api table");
    }
    if (!mod->init) {
        return refuse(e, MOTECH_ERR_CONTRACT, "GameMod callback init is missing");
    }
    if (!mod->shutdown) {
        return refuse(e, MOTECH_ERR_CONTRACT, "GameMod callback shutdown is missing");
    }
    if (!mod->tick) {
        return refuse(e, MOTECH_ERR_CONTRACT, "GameMod callback tick is missing");
    }
    if (!mod->render) {
        return refuse(e, MOTECH_ERR_CONTRACT, "GameMod callback render is missing");
    }
    if (!mod->on_input) {
        return refuse(e, MOTECH_ERR_CONTRACT, "GameMod callback on_input is missing");
    }
    if (e->cfg.config_dir) {
        /* Saved cvars and binds apply before the GameMod registers its own. */
        char *text = nullptr;
        if (motech_config_read_file(e->config, "config.cfg", &text) == MOTECH_OK) {
            (void)motech_config_load_text(e->config, text);
            free(text);
        }
    }
    int rc = mod->init(mod->self, &e->host);
    if (rc != MOTECH_OK) {
        return rc;
    }
    e->mod = mod;
    e->booted = true;
    e->accumulator = 0.0;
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

int motech_engine_advance(MoTechEngine *e, double dt) {
    if (!e || !e->booted) {
        return MOTECH_ERR_INVALID;
    }
    if (!(dt >= 0.0) || isinf(dt)) {
        return MOTECH_ERR_INVALID;
    }
    e->accumulator += dt;
    int steps = 0;
    while (e->accumulator + EPSILON >= e->fixed_dt) {
        if ((uint32_t)steps >= e->cfg.max_steps_per_frame) {
            e->accumulator = 0.0;
            break;
        }
        if (e->mod->tick) {
            e->mod->tick(e->mod->self, e->fixed_dt);
        }
        e->accumulator -= e->fixed_dt;
        e->ticks++;
        steps++;
    }
    if (e->accumulator < 0.0) {
        e->accumulator = 0.0;
    }
    if (e->mod->render) {
        e->mod->render(e->mod->self, motech_engine_alpha(e));
    }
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
    return e->fixed_dt;
}

double motech_engine_alpha(const MoTechEngine *e) {
    double a = e->accumulator / e->fixed_dt;
    return a < 0.0 ? 0.0 : (a > 1.0 ? 1.0 : a);
}

uint64_t motech_engine_tick_count(const MoTechEngine *e) {
    return e->ticks;
}
