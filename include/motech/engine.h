#ifndef MOTECH_ENGINE_H
#define MOTECH_ENGINE_H

#include <stddef.h>
#include <stdint.h>

#include "motech/console.h"
#include "motech/cvar.h"
#include "motech/input.h"
#include "motech/plugin.h"
#include "motech/status.h"

MOTECH_EXTERN_C_BEGIN

typedef enum MoTechLogLevel {
    MOTECH_LOG_DEBUG = 0,
    MOTECH_LOG_INFO,
    MOTECH_LOG_WARN,
    MOTECH_LOG_ERROR
} MoTechLogLevel;

typedef struct MoTechHost MoTechHost;

/* Services the engine lends to plugins. Every function takes the host as first argument. */
struct MoTechHost {
    uint32_t abi_version;
    void *engine;
    void (*log)(const MoTechHost *host, int level, const char *message);
    const MoTechCvar *(*cvar_register)(const MoTechHost *host, const char *name, const char *def,
                                       uint32_t flags);
    int (*cvar_set)(const MoTechHost *host, const char *name, const char *value);
    int (*cmd_register)(const MoTechHost *host, const char *name, MoTechCmdFn fn, void *user,
                        const char *help);
    int (*cmd_exec)(const MoTechHost *host, const char *line);
    double (*clock)(const MoTechHost *host); /* seconds, monotonic */
    /* Resolved through the registered Pack plugin. */
    int (*pack_exists)(const MoTechHost *host, const char *path);
    int (*pack_read)(const MoTechHost *host, const char *path, void **data, size_t *size);
    void (*pack_free)(const MoTechHost *host, void *data);
    const MoTechPluginInfo *(*query_plugin)(const MoTechHost *host, uint32_t kind);
};

/* GameMod plugin contract. Every member may be NULL. */
typedef struct MoTechGameModApi {
    void *self;
    int (*init)(void *self, const MoTechHost *host); /* nonzero aborts boot */
    void (*shutdown)(void *self);
    void (*tick)(void *self, double fixed_dt);
    void (*render)(void *self, double alpha); /* alpha is 0 to 1 between ticks */
    void (*on_input)(void *self, const MoTechInputEvent *event);
} MoTechGameModApi;

typedef struct MoTechEngineConfig {
    double fixed_hz;              /* simulation rate, 0 selects 60 */
    uint32_t max_steps_per_frame; /* spiral guard, 0 selects 8 */
    double (*clock)(void *user);  /* seconds, NULL selects the system monotonic clock */
    void *clock_user;
    void (*log)(void *user, int level, const char *message); /* NULL selects stderr */
    void *log_user;
} MoTechEngineConfig;

typedef struct MoTechEngine MoTechEngine;

/* `config` may be NULL for defaults. */
MoTechEngine *motech_engine_create(const MoTechEngineConfig *config);
void motech_engine_destroy(MoTechEngine *engine);

const MoTechHost *motech_engine_host(const MoTechEngine *engine);
MoTechPluginRegistry *motech_engine_plugins(MoTechEngine *engine);
MoTechCvarRegistry *motech_engine_cvars(MoTechEngine *engine);
MoTechConsole *motech_engine_console(MoTechEngine *engine);

int motech_engine_register_plugin(MoTechEngine *engine, const MoTechPluginInfo *info);

/* Runs init of the registered GameMod. */
int motech_engine_boot(MoTechEngine *engine);
void motech_engine_shutdown(MoTechEngine *engine);

/*
 * Advances by `dt` seconds: runs as many fixed ticks as fit (at most
 * max_steps_per_frame, extra time is dropped) then one render with the
 * interpolation alpha. Returns the tick count or a negative status.
 */
int motech_engine_advance(MoTechEngine *engine, double dt);
/* Same as advance with the dt measured from the configured clock. */
int motech_engine_frame(MoTechEngine *engine);
/* Drains the Input plugin into the GameMod. Returns the event count. */
int motech_engine_pump_input(MoTechEngine *engine);

double motech_engine_fixed_dt(const MoTechEngine *engine);
double motech_engine_alpha(const MoTechEngine *engine);
uint64_t motech_engine_tick_count(const MoTechEngine *engine);

MOTECH_EXTERN_C_END

#endif
