#ifndef MOTECH_MOA_INTERNAL_H
#define MOTECH_MOA_INTERNAL_H

#include "motech_moa.h"

/* Private seams between the files of the plugin. */

/** A file that the build put into the program. */
typedef struct MoaFile {
    const char *name;
    const uint8_t *bytes;
    size_t size;
} MoaFile;

/** The table of the engine modules, engine.capabilities.json. */
extern const MoaFile motech_moa_engine_table[];

/** A loaded module. */
typedef struct MoaUnit {
    struct MoaUnit *next;
    MoaModule *module;
    uint64_t digest; /* of the wasm bytes, which names the module in a saved state */
    char name[MOTECH_MOA_NAME_BYTES];
} MoaUnit;

/** An attached instance. The slots are sorted by entity and then by serial. */
typedef struct MoaSlot {
    MoaInstance *instance;
    const MoaUnit *unit;
    MoaEntity entity;
    uint64_t serial; /* from 1, in the order of attachment */
    bool started;
    char behavior[MOTECH_MOA_NAME_BYTES];
} MoaSlot;

/** An event that waits for the end of the running handler. */
typedef struct MoaWaiting {
    MoaEntity entity; /* 0 for all */
    MoTechMoaEvent event;
} MoaWaiting;

/** A cue that left the running tick. */
typedef struct MoaCue {
    uint32_t kind;
    uint32_t entity;
    uint32_t value;
} MoaCue;

/** The state of one plugin between two calls and during one. */
struct MoTechMoa {
    MoTechMoaConfig config;
    MoaRuntime *runtime;
    MoaUnit *units;
    MoaSlot *slots; /* max_instances */
    MoaSlot *spare; /* max_instances, where a restore builds the new list */
    uint32_t count;
    uint32_t unstarted;
    uint64_t next_serial;
    MoaWaiting *waiting; /* max_events */
    uint32_t waiting_count;
    uint32_t waiting_next;
    MoTechMoaLoop *loops; /* max_loops, sorted by entity and then by value */
    uint32_t loop_count;
    bool active;           /* a handler or a waiting event runs */
    bool refused;          /* the arguments of an event did not fit in this call */
    const MoaUnit *source; /* the module of the running handler, for a fault */
    int start;
    int tick;
    uint64_t cue_tick;
    uint32_t cue_count;
    MoaCue cues[MOTECH_TICK_EVENTS_MAX];
};

/** The longest line that the plugin logs. */
enum { MOA_LINE_BYTES = 400 };

/** Writes a line to the log of the engine. */
void motech_moa_log(const MoTechMoa *moa, int level, const char *line);
/** Copies a text of `size` bytes with its end. False when it is empty or too long. */
bool motech_moa_name(char out[MOTECH_MOA_NAME_BYTES], const char *text, size_t size);
/** Repeats a cue at an entity. False when max_loops cues repeat already and this is not one. */
bool motech_moa_loop_start(MoTechMoa *moa, MoaEntity entity, uint32_t value);
/** Ends a cue of an entity, if it repeats. */
void motech_moa_loop_stop(MoTechMoa *moa, MoaEntity entity, uint32_t value);
/** Ends every cue of an entity. False when it had none. */
bool motech_moa_loop_drop(MoTechMoa *moa, MoaEntity entity);
/** Binds the engine modules that the config offers. */
bool motech_moa_bind_engine(MoTechMoa *moa, MoaError *error);
/** The index of the first slot after an entity and a serial, or the count of slots. */
uint32_t motech_moa_slot_after(const MoTechMoa *moa, MoaEntity entity, uint64_t serial);

#endif
