#include "motech/engine.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#include "motech/pack.h"

#define DEFAULT_HZ 60.0
#define DEFAULT_MAX_STEPS 8u
#define EPSILON 1e-9

struct MoTechEngine {
    MoTechEngineConfig cfg;
    MoTechHost host;
    MoTechPluginRegistry *plugins;
    MoTechCvarRegistry *cvars;
    MoTechConsole *console;
    double fixed_dt;
    double accumulator;
    double last_time;
    int have_time;
    uint64_t ticks;
    int booted;
    const MoTechGameModApi *mod;
};

static double system_clock(void *user) {
    (void)user;
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}

static void stderr_log(void *user, int level, const char *message) {
    static const char *const names[] = {"debug", "info", "warn", "error"};
    (void)user;
    if (level < 0 || level > MOTECH_LOG_ERROR) {
        level = MOTECH_LOG_ERROR;
    }
    fprintf(stderr, "[%s] %s\n", names[level], message);
}

static MoTechEngine *self_of(const MoTechHost *host) {
    return (MoTechEngine *)host->engine;
}

static void host_log(const MoTechHost *host, int level, const char *message) {
    MoTechEngine *e = self_of(host);
    e->cfg.log(e->cfg.log_user, level, message ? message : "");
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
    return info ? (const MoTechPackApi *)info->api : NULL;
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

MoTechEngine *motech_engine_create(const MoTechEngineConfig *config) {
    MoTechEngine *e = (MoTechEngine *)calloc(1, sizeof(MoTechEngine));
    if (!e) {
        return NULL;
    }
    if (config) {
        e->cfg = *config;
    }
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
    e->fixed_dt = 1.0 / e->cfg.fixed_hz;
    e->plugins = motech_plugin_registry_create();
    e->cvars = motech_cvar_registry_create();
    e->console = e->cvars ? motech_console_create(e->cvars) : NULL;
    if (!e->plugins || !e->cvars || !e->console) {
        motech_engine_destroy(e);
        return NULL;
    }
    motech_console_set_output(e->console, console_to_log, e);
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

int motech_engine_register_plugin(MoTechEngine *e, const MoTechPluginInfo *info) {
    return e ? motech_plugin_register(e->plugins, info) : MOTECH_ERR_INVALID;
}

int motech_engine_boot(MoTechEngine *e) {
    if (!e) {
        return MOTECH_ERR_INVALID;
    }
    if (e->booted) {
        return MOTECH_ERR_EXISTS;
    }
    const MoTechPluginInfo *info = motech_plugin_find(e->plugins, MOTECH_PLUGIN_GAMEMOD);
    if (!info) {
        return MOTECH_ERR_NOT_FOUND;
    }
    const MoTechGameModApi *mod = (const MoTechGameModApi *)info->api;
    if (mod->init) {
        int rc = mod->init(mod->self, &e->host);
        if (rc != MOTECH_OK) {
            return rc;
        }
    }
    e->mod = mod;
    e->booted = 1;
    e->accumulator = 0.0;
    e->ticks = 0;
    e->have_time = 0;
    return MOTECH_OK;
}

void motech_engine_shutdown(MoTechEngine *e) {
    if (e && e->booted) {
        if (e->mod->shutdown) {
            e->mod->shutdown(e->mod->self);
        }
        e->booted = 0;
        e->mod = NULL;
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
    e->have_time = 1;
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
        if (e->mod->on_input) {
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
