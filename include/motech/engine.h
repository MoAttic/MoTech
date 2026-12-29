#ifndef MOTECH_ENGINE_H
#define MOTECH_ENGINE_H

#include <stddef.h>
#include <stdint.h>

#include "motech/config.h"
#include "motech/console.h"
#include "motech/cvar.h"
#include "motech/frame_ring.h"
#include "motech/fs.h"
#include "motech/input.h"
#include "motech/plugin.h"
#include "motech/rng.h"
#include "motech/safety.h"
#include "motech/state.h"
#include "motech/status.h"
#include "motech/tick.h"

/**
 * @module The engine core: host services for plugins, GameMod contract, boot and the fixed loop.
 * The loop runs at an exact rate of two integers. A GameMod MUST set every mandatory callback and
 * MUST change its tick state only inside a tick.
 */

/**
 * The severity of a log message.
 * @behavior Orders log messages from debug to error.
 * @invariant MOTECH_LOG_DEBUG is 0 and each level is one higher than the last.
 */
typedef enum MoTechLogLevel {
    MOTECH_LOG_DEBUG = 0,
    MOTECH_LOG_INFO,
    MOTECH_LOG_WARN,
    MOTECH_LOG_ERROR
} MoTechLogLevel;

typedef struct MoTechHost MoTechHost;

/**
 * Services the engine lends to plugins. Every function takes the host as first argument.
 * @behavior Offers log, cvar, command, clock, pack, plugin query, tick rate and tick event services
 * to a plugin.
 * @invariant The pack services resolve through the registered Pack plugin. A command that changes
 * the simulation goes through cmd_register_simulation, and a cvar that a tick reads carries
 * MOTECH_CVAR_SIMULATION. A tick that calls clock fails with MOTECH_ERR_CONTRACT.
 */
struct MoTechHost {
    MoTechTableHeader table;
    void *engine;
    void (*log)(const MoTechHost *host, int level, const char *message);
    const MoTechCvar *(*cvar_register)(const MoTechHost *host, const char *name, const char *def,
                                       uint32_t flags);
    int (*cvar_set)(const MoTechHost *host, const char *name, const char *value);
    int (*cmd_register)(const MoTechHost *host, const char *name, MoTechCmdFn fn, void *user,
                        const char *help);
    int (*cmd_exec)(const MoTechHost *host, const char *line);
    double (*clock)(const MoTechHost *host); /* seconds, monotonic, for the picture only */
    /* Resolved through the registered Pack plugin. */
    int (*pack_exists)(const MoTechHost *host, const char *path);
    int (*pack_read)(const MoTechHost *host, const char *path, void **data, size_t *size);
    void (*pack_free)(const MoTechHost *host, void *data);
    const MoTechPluginInfo *(*query_plugin)(const MoTechHost *host, uint32_t kind);
    MoTechTickRate (*tick_rate)(const MoTechHost *host);
    /* Registers a command that changes the simulation. It runs at the top of the next tick. */
    int (*cmd_register_simulation)(const MoTechHost *host, const char *name, MoTechCmdFn fn,
                                   void *user, const char *help);
    /* The number of the running tick, or of the next one outside a tick. */
    uint64_t (*tick)(const MoTechHost *host);
    /* Sends an event out of a tick. on_event gets each event once, whatever a rollback runs again.
     * Returns MOTECH_ERR_INVALID outside a tick and MOTECH_ERR_FULL past the limits of tick.h. */
    int (*emit)(const MoTechHost *host, const MoTechTickEvent *event);
};

/**
 * GameMod plugin contract. init, shutdown, tick, render, on_input, reseed, state and on_event are
 * all mandatory: motech_engine_boot refuses a GameMod that leaves one nullptr. reload, reconfigure
 * and on_view_input are optional live hooks.
 * @behavior Lets a game run inside the engine through eight callbacks and three optional hooks.
 * @invariant Every mandatory callback is set. A nonzero init result aborts boot. An optional
 * hook may stay nullptr and is then never called. Only tick, on_input, reseed, reconfigure and a
 * simulation command change tick state. render, on_event and on_view_input never do.
 */
typedef struct MoTechGameModApi {
    MoTechTableHeader table;
    void *self;
    int (*init)(void *self, const MoTechHost *host); /* nonzero aborts boot */
    void (*shutdown)(void *self);
    void (*tick)(void *self, double fixed_dt);
    void (*render)(void *self, double alpha);                    /* alpha is 0 to 1 between ticks */
    void (*on_input)(void *self, const MoTechInputEvent *event); /* at the top of a tick */
    /* Optional. Runs after the content packs were swapped, so the game drops cached assets. */
    void (*reload)(void *self, const MoTechHost *host);
    /* Optional. Runs after the fixed rate changed, with the new exact rate. */
    void (*reconfigure)(void *self, MoTechTickRate rate);
    /* Mandatory. Restarts every random sequence of the game from the seed, Shared and Local. Runs
     * once at boot after init and before the first tick, on a change of g_rngSeed and on each rng
     * reset at a scenario start. The seed is never 0. */
    void (*reseed)(void *self, uint64_t seed);
    /* Optional. Runs at once for each event that on_input gets later, also while paused. It serves
     * the own view angle and the menus. */
    void (*on_view_input)(void *self, const MoTechInputEvent *event);
    /* Mandatory. Writes the parts of the tick state: the game, its random numbers, its physics and
     * its animation. A count of 0 declares a game without tick state. */
    int (*state)(void *self, MoTechStateSet *out);
    /* Mandatory. Gets each new tick event once, after its tick, to play a sound or show a prompt.
     */
    void (*on_event)(void *self, const MoTechTickEvent *event);
} MoTechGameModApi;

/**
 * Engine creation settings.
 * @behavior Sets the simulation rate, the step cap, the clock, the log sink and the config folder.
 * @invariant The size prefix is mandatory. Every other zero or nullptr field selects its documented
 * default.
 */
typedef struct MoTechEngineConfig {
    MoTechTableHeader table;
    MoTechTickRate tick_rate;     /* simulation rate, {0, 0} selects 60 ticks per second */
    uint32_t max_steps_per_frame; /* spiral guard, 0 selects 8 */
    /* Seconds, nullptr selects the system monotonic clock. A netplay client passes the steered
     * clock of its session here, which holds its lead over the host without a change of the step.
     */
    double (*clock)(void *user);
    void *clock_user;
    void (*log)(void *user, int level, const char *message); /* nullptr selects stderr */
    void *log_user;
    /*
     * Folder for config.cfg and the files of writeconfig, nullptr selects the
     * current folder. When set, boot runs config.cfg from it if it exists, and refuses
     * when the file exists and cannot be read.
     */
    MOTECH_NULLABLE(const char *) config_dir;
    /* File system seam for the config files, nullptr selects the real disk. It must outlive the
     * engine. */
    MOTECH_NULLABLE(const MoTechFs *) fs;
    /* Source of the boot seed used while g_rngSeed is 0, nullptr selects the clocks of the system.
     * Called once at creation. It MUST NOT use a pointer value. */
    uint64_t (*entropy)(void *user);
    void *entropy_user;
} MoTechEngineConfig;

/**
 * The engine.
 * @behavior Owns the plugin registry, the cvars, the console, the config and the fixed loop.
 * @invariant The caller destroys the engine exactly once.
 */
typedef struct MoTechEngine MoTechEngine;

/**
 * Creates an engine. `config` may be nullptr for defaults.
 * @behavior Returns a new engine. Returns nullptr on failure, on a bad size prefix and on a rate
 * that is neither {0, 0} nor valid.
 * @invariant The engine is not booted and holds no plugin.
 */
[[nodiscard]] MOTECH_NULLABLE(MoTechEngine *)
    motech_engine_create(const MoTechEngineConfig *config);
/**
 * Destroys an engine.
 * @behavior Frees the engine and everything it owns.
 * @invariant Every pointer taken from the engine is invalid afterwards.
 */
void motech_engine_destroy(MoTechEngine *engine);

/**
 * The host table of the engine.
 * @behavior Returns the services lent to plugins.
 * @invariant The table lives as long as the engine.
 */
const MoTechHost *motech_engine_host(const MoTechEngine *engine MOTECH_BORROWED);
/**
 * The plugin registry of the engine.
 * @behavior Returns the registry that holds the plugins.
 * @invariant The registry lives as long as the engine.
 */
MoTechPluginRegistry *motech_engine_plugins(MoTechEngine *engine MOTECH_BORROWED);
/**
 * The cvar registry of the engine.
 * @behavior Returns the registry that holds the cvars.
 * @invariant The registry lives as long as the engine.
 */
MoTechCvarRegistry *motech_engine_cvars(MoTechEngine *engine MOTECH_BORROWED);
/**
 * The console of the engine.
 * @behavior Returns the console that runs commands.
 * @invariant The console lives as long as the engine.
 */
MoTechConsole *motech_engine_console(MoTechEngine *engine MOTECH_BORROWED);
/**
 * The config of the engine. Owns the commands writeconfig, bind, unbind, unbindall and seta.
 * @behavior Returns the config that saves and loads archived cvars and binds.
 * @invariant Boot demands the commands of the config.
 */
MoTechConfig *motech_engine_config(MoTechEngine *engine MOTECH_BORROWED);
/**
 * The file system seam the engine was created with.
 * @behavior Returns the table used for every disk access of the engine.
 * @invariant The result is never nullptr.
 */
MOTECH_NONNULL(const MoTechFs *) motech_engine_fs(const MoTechEngine *engine);

/**
 * Registers a plugin on the engine.
 * @behavior Stores the plugin in the registry of the engine.
 * @invariant The refusals are those of motech_plugin_register.
 */
int motech_engine_register_plugin(MoTechEngine *engine, const MoTechPluginInfo *info);

/**
 * Validates the contract, then runs init of the registered GameMod. Refuses with
 * MOTECH_ERR_CONSOLE when the demanded console or one of its built in commands
 * is missing, MOTECH_ERR_CONTRACT when a core subsystem, a host service or a
 * GameMod callback such as reseed is missing, MOTECH_ERR_NOT_FOUND without a GameMod and
 * MOTECH_ERR_VERSION on an incompatible ABI. A saved config that cannot be read, a failed init and
 * bad state parts refuse with their own status.
 * @behavior Boots the engine and the GameMod, logs the seed of the run and reseeds the GameMod from
 * it. A refusal gives a status and a message.
 * @invariant A refused boot runs no GameMod callback but init, state and shutdown. The message
 * names the missing callback, the config, the failed init or the bad state. A null engine returns
 * MOTECH_ERR_INVALID and a booted one MOTECH_ERR_EXISTS.
 */
[[nodiscard]] int motech_engine_boot(MoTechEngine *engine);
/**
 * Describes the last boot refusal.
 * @behavior Returns the message of the last refusal, or "" when none happened.
 * @invariant The result is never nullptr.
 */
MOTECH_NONNULL(const char *)
motech_engine_contract_error(const MoTechEngine *engine MOTECH_BORROWED);
/**
 * Shuts the GameMod down.
 * @behavior Runs shutdown of the GameMod once.
 * @invariant The engine stays valid until it is destroyed.
 */
void motech_engine_shutdown(MoTechEngine *engine);

/**
 * Advances by `dt` seconds: runs as many fixed ticks as fit (at most
 * max_steps_per_frame, extra time is dropped) then one render with the
 * interpolation alpha. Returns the tick count or a negative status.
 * @behavior Runs the fixed ticks and one render for the elapsed time. While paused it only renders.
 * @invariant No more than max_steps_per_frame ticks run in one call. Tick boundaries come from the
 * two integers of the rate, so a long run never drifts. A tick that failed ends the call with its
 * status and without a render.
 */
int motech_engine_advance(MoTechEngine *engine, double dt);
/**
 * Sets the timing ring of the frames. A null ring removes it.
 * @behavior Records the dt, the tick count and the alpha of every later frame that renders, so the
 * spike hook of the ring runs after the picture.
 * @invariant The ring belongs to the caller and must outlive the engine or be removed. It never
 * changes the simulation.
 */
void motech_engine_set_frame_ring(MoTechEngine *engine, MoTechFrameRing *ring);
/**
 * Names the time between two pictures as they reach the screen: the refresh of the display, or the
 * slot of a frame cap when that is longer.
 * @behavior Every later motech_engine_frame advances by whole periods of it. 0, the value of a new
 * engine, means that the pictures come at no fixed rate, such as on a variable refresh display.
 * @invariant Returns MOTECH_ERR_INVALID and keeps the period on a null engine or a period that is
 * negative or not finite. It never changes the tick rate.
 */
int motech_engine_set_picture_period(MoTechEngine *engine, double period_ns);
/**
 * Same as advance with the dt of one picture, taken from the configured clock.
 * @behavior Advances by the whole picture periods that passed (motech/picture_clock.h), so an early
 * or late wake up moves nothing on the screen. Without a period it advances by what the last even
 * wake ups show, and as measured where they are not even. A picture that a start or a dropped stall
 * left on the edge of a tick moves off it once.
 * @invariant The time given out stays with the configured clock. The timing ring gets the measured
 * time. Every tick still gets exactly the fixed dt. A clock that reads no time from 0 up returns
 * MOTECH_ERR_INVALID and the next good reading starts over.
 */
int motech_engine_frame(MoTechEngine *engine);
/**
 * Drains the Input plugin. The console sees every event first and captures it
 * while open (and on its toggle key), so the GameMod only receives what the
 * console passes on. Returns the number of events drained.
 * @behavior Polls every pending input event and routes it to the console. The rest goes to
 * on_view_input at once and to on_input at the top of the next tick.
 * @invariant A captured event never reaches the GameMod. An event without room in the next tick
 * stays in the plugin. While paused, motion is dropped and only the last value of a key counts.
 * Returns MOTECH_ERR_INVALID before boot.
 */
int motech_engine_pump_input(MoTechEngine *engine);

/* The cvar that holds the rate as the text "ticks/period_ns", both in decimal digits. */
#define MOTECH_CVAR_ENGINE_TICK_RATE "engine.tick_rate"

/**
 * Changes the simulation rate while the engine runs.
 * @behavior Accepts a valid rate, keeps the interpolation alpha, mirrors the rate into the cvar
 * engine.tick_rate and runs the optional reconfigure hook of the GameMod. Setting the cvar
 * engine.tick_rate has the same effect. On a booted engine the change applies in the next tick.
 * @invariant A refused rate returns MOTECH_ERR_INVALID and changes nothing.
 */
int motech_engine_set_tick_rate(MoTechEngine *engine, MoTechTickRate rate);
/**
 * The simulation rate.
 * @behavior Returns the current exact rate.
 * @invariant motech_tick_rate_valid is true for the result.
 */
MoTechTickRate motech_engine_tick_rate(const MoTechEngine *engine);
/**
 * Tells the booted GameMod that the content packs were swapped.
 * @behavior Runs the optional reload hook of the GameMod with the host table.
 * @invariant Returns MOTECH_ERR_INVALID before boot and MOTECH_ERR_UNSUPPORTED when the
 * GameMod has no reload hook, so a caller never assumes a reload that did not happen.
 */
int motech_engine_reload(MoTechEngine *engine);

/**
 * Restarts the random sequences of the game, as a scenario start does. The console command
 * rng_reset does the same, so a game or a demo script calls it through cmd_exec.
 * @behavior Runs the reseed hook of the GameMod with the seed of the run, at once inside a tick and
 * else at the top of the next one.
 * @invariant Returns MOTECH_ERR_INVALID before boot and MOTECH_ERR_FULL when the next tick has no
 * room for another input.
 */
int motech_engine_reset_rng(MoTechEngine *engine);
/* The read only cvar that shows the boot seed. */
#define MOTECH_CVAR_ENGINE_BOOT_SEED "engine.boot_seed"
/**
 * The seed of the run.
 * @behavior Returns the value of the cvar g_rngSeed, or the boot entropy seed while it is 0.
 * Boot logs the value, so setting g_rngSeed to it replays the run.
 * @invariant The value is stable until the cvar changes. A boot entropy seed is never 0. It is part
 * of the saved state and the cvar engine.boot_seed shows it.
 */
uint64_t motech_engine_rng_seed(const MoTechEngine *engine);

/**
 * The fixed step.
 * @behavior Returns the length of one fixed tick in seconds.
 * @invariant The value is period_ns divided by ticks and by MOTECH_NS_PER_SECOND.
 */
double motech_engine_fixed_dt(const MoTechEngine *engine);
/**
 * The interpolation alpha.
 * @behavior Returns the fraction of a tick left over after the last advance.
 * @invariant The value is from 0 to 1.
 */
double motech_engine_alpha(const MoTechEngine *engine);
/**
 * The tick count.
 * @behavior Returns the number of fixed ticks run since boot.
 * @invariant Only a restore of a saved state lowers the count.
 */
uint64_t motech_engine_tick_count(const MoTechEngine *engine);

#endif
