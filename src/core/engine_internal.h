#ifndef MOTECH_CORE_ENGINE_INTERNAL_H
#define MOTECH_CORE_ENGINE_INTERNAL_H

#include "motech/engine.h"
#include "motech/picture_clock.h"
#include "motech/step.h"

/*
 * Private seams between the loop in engine.c and the tick in tick.c. No other file includes this
 * header.
 */

/** Sizes of the fixed buffers of an engine. */
enum { MOTECH_ENGINE_PENDING_EVENTS = 256, MOTECH_ENGINE_ERROR_BYTES = 160 };

/** What names one event within its tick. */
typedef struct MoTechEventKey {
    uint32_t kind;
    uint32_t entity;
    uint32_t serial;
} MoTechEventKey;

/** The events that were delivered for one tick. */
typedef struct MoTechEventSlot {
    uint64_t tag; /* the tick plus 1, 0 while the slot is empty */
    uint32_t count;
    MoTechEventKey keys[MOTECH_TICK_EVENTS_MAX];
} MoTechEventSlot;

/** Everything of one engine. */
struct MoTechEngine {
    MoTechEngineConfig cfg;
    MoTechHost host;
    MoTechPluginRegistry *plugins;
    MoTechCvarRegistry *cvars;
    const MoTechCvar *seed_cvar; /* g_rngSeed, registered at creation */
    MoTechConsole *console;
    MoTechConfig *config;
    MoTechStepClock loop;        /* the simulated time of the loop */
    MoTechFrameRing *frames;     /* the timing ring of the caller, or nullptr */
    MoTechPictureClock pictures; /* the time of the pictures, for motech_engine_frame */
    double picture_ns;           /* the time between two pictures, 0 at no fixed rate */
    bool booted;
    bool paused;
    bool in_tick;   /* a tick runs, so a change to the simulation applies at once */
    bool restoring; /* a saved state comes back, so its cvars apply at once */
    int fault;      /* what a callback of the running tick did wrong */
    uint64_t ticks;
    uint64_t boot_seed; /* entropy drawn at creation, used while g_rngSeed is 0 */
    const MoTechGameModApi *mod;
    MoTechTickRecorderFn recorder;
    void *recorder_user;
    uint32_t queued;
    uint32_t pending;
    MoTechTickEntry queue[MOTECH_TICK_ENTRIES_MAX];       /* the inputs of the next tick */
    MoTechTickEvent events[MOTECH_ENGINE_PENDING_EVENTS]; /* the new events of the last tick */
    MoTechEventSlot delivered[MOTECH_TICK_EVENT_WINDOW];
    MoTechStatePart parts[MOTECH_STATE_PARTS_MAX];
    char error[MOTECH_ENGINE_ERROR_BYTES];
};

/* ---- engine.c ---- */

/** Sets the boot seed and shows it in its read only cvar. */
int motech_engine_show_boot_seed(MoTechEngine *e, uint64_t seed);

/* ---- tick.c ---- */

/** Runs the next tick with the inputs that wait, records them and delivers its events. */
int motech_tick_run_queued(MoTechEngine *e);
/** Puts an input event into the next tick. False when the queue has no room. */
bool motech_tick_queue_event(MoTechEngine *e, const MoTechInputEvent *event);
/** The deferral of the console: keeps a simulation command for the next tick. */
int motech_tick_defer_command(void *engine, const char *text);
/** The deferral of the cvars: keeps a simulation cvar set for the next tick. */
int motech_tick_defer_cvar(void *engine, const char *name, const char *value);
/** The host service emit: keeps an event that was not delivered before. */
int motech_tick_emit(const MoTechHost *host, const MoTechTickEvent *event);
/** Collects the parts of the engine and of its GameMod. */
int motech_tick_collect_state(MoTechEngine *e, MoTechStateSet *out);
/** Registers the console commands pause and step. */
bool motech_tick_register_commands(MoTechEngine *e);

#endif
