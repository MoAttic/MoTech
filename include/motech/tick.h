#ifndef MOTECH_TICK_H
#define MOTECH_TICK_H

#include <stddef.h>
#include <stdint.h>

#include "motech/input.h"
#include "motech/state.h"
#include "motech/status.h"
#include "motech/vec3.h"

/**
 * @module One tick of the engine: its inputs, its events, its state, the pause and the single step.
 * A tick is a pure step from the prior state, the tick inputs and the seed to the next state. A
 * tick MUST NOT read a clock, a pointer value, a thread order or a file order.
 */

typedef struct MoTechEngine MoTechEngine;

/* The bytes of the text of a tick input, with its end. */
#define MOTECH_TICK_ENTRY_TEXT_BYTES 256u
/* The most inputs of one tick. */
#define MOTECH_TICK_ENTRIES_MAX 256u
/* The ticks for which the engine remembers which events it delivered. */
#define MOTECH_TICK_EVENT_WINDOW 256u
/* The most events of one tick. */
#define MOTECH_TICK_EVENTS_MAX 64u

/**
 * What a tick input carries.
 * @behavior `EVENT` is a key, an axis or a motion. `COMMAND` is a console statement whose command
 * changes the simulation. `CVAR` is the name of a simulation cvar, one space and its new value.
 * @invariant 0 is not a kind.
 */
typedef enum MoTechTickEntryKind : uint32_t {
    MOTECH_TICK_ENTRY_EVENT = 1,
    MOTECH_TICK_ENTRY_COMMAND,
    MOTECH_TICK_ENTRY_CVAR
} MoTechTickEntryKind;

/**
 * One input of a tick.
 * @behavior Holds an input event or a text, by its kind.
 * @invariant The text ends within its bytes and is empty for an EVENT. The event is zero for every
 * other kind.
 */
typedef struct MoTechTickEntry {
    uint32_t kind; /* MoTechTickEntryKind */
    MoTechInputEvent event;
    char text[MOTECH_TICK_ENTRY_TEXT_BYTES];
} MoTechTickEntry;

/**
 * Something a tick tells the outside, such as a sound or a prompt.
 * @behavior Names the tick, a kind and values that the game defines, and a place in the world.
 * @invariant The tick, the kind, the entity and the serial name one event. A game that sends two
 * alike in one tick gives each its own serial. Tick state never depends on an event.
 */
typedef struct MoTechTickEvent {
    uint64_t tick;
    uint32_t kind;
    uint32_t entity;
    uint32_t serial;
    uint32_t value;
    MoTechVec3 position;
    uint32_t reserved;
} MoTechTickEvent;

/**
 * Sees the inputs of each tick that the engine runs by itself.
 * @behavior Is called after the tick with its number and its inputs, so a replay can hold them.
 * @invariant The inputs are valid during the call only. motech_engine_run_tick never calls it.
 */
typedef void (*MoTechTickRecorderFn)(void *user, uint64_t tick, const MoTechTickEntry *inputs,
                                     size_t count);

/**
 * Runs one tick from given inputs, as a replay or a rollback does.
 * @behavior Applies the inputs in order, runs the tick of the GameMod and delivers its new events.
 * The waiting inputs, the pause, the loop time and the picture stay as they are.
 * @invariant Returns MOTECH_ERR_INVALID before boot, inside a tick and for a malformed input,
 * such as an event with a number that is not finite. The queue of the engine drops such events. A
 * tick that read the host clock returns MOTECH_ERR_CONTRACT. An engine at the tick count
 * UINT64_MAX returns MOTECH_ERR_FULL and runs nothing, since no tick could follow it. Equal states
 * and inputs give equal states.
 */
[[nodiscard]] int motech_engine_run_tick(MoTechEngine *engine, const MoTechTickEntry *inputs,
                                         size_t count);
/**
 * Sets the recorder of the tick inputs. A null function removes it.
 * @behavior Hands the inputs of every later tick to the recorder.
 * @invariant The recorder never changes the simulation.
 */
void motech_engine_set_recorder(MoTechEngine *engine, MoTechTickRecorderFn fn, void *user);

/**
 * Pauses or resumes the whole engine. The console command pause does the same.
 * @behavior Stops every tick from the next advance on. The picture still draws, with the alpha of
 * the moment of the pause.
 * @invariant No tick runs and no time is kept while paused, so a resume never catches up.
 */
void motech_engine_set_paused(MoTechEngine *engine, bool paused);
/**
 * Tests the pause.
 * @behavior Returns true while the engine is paused.
 * @invariant A fresh boot is never paused.
 */
[[nodiscard]] bool motech_engine_paused(const MoTechEngine *engine);
/**
 * Runs one tick and stops. The console command step does the same.
 * @behavior Pauses the engine, then runs one tick with the inputs that wait.
 * @invariant Exactly one tick runs and the alpha stays. The refusals are those of
 * motech_engine_run_tick.
 */
[[nodiscard]] int motech_engine_step(MoTechEngine *engine);

/**
 * The whole tick state of a booted engine.
 * @behavior Writes a set with the part "engine" first and the parts of the GameMod after it. The
 * functions of motech/state.h save, restore and hash it. Rollback, rewind and savestate all use it.
 * @invariant The part "engine" holds the tick count, the boot seed and every simulation cvar. It
 * refuses a save, a restore and a hash inside a tick. The set is valid until the next call. Returns
 * MOTECH_ERR_INVALID before boot and MOTECH_ERR_CONTRACT for bad parts of the GameMod.
 */
[[nodiscard]] int motech_engine_state(MoTechEngine *engine, MoTechStateSet *out);
/**
 * Forgets which events were delivered, for a savestate or a rewind that plays on from there.
 * @behavior Makes the next event of every tick count as new.
 * @invariant A rollback never calls it, or a sound plays twice.
 */
void motech_engine_forget_events(MoTechEngine *engine);

#endif
