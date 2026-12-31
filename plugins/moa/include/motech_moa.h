#ifndef MOTECH_MOA_H
#define MOTECH_MOA_H

#include <moa.h>
#include <stddef.h>
#include <stdint.h>

#include "motech/engine.h"
#include "motech/input.h"
#include "motech/physics_state.h"
#include "motech/safety.h"
#include "motech/shared_random.h"
#include "motech/state.h"
#include "motech/vec3.h"

/**
 * @module The MoA script plugin. It runs sandboxed MoA modules inside the fixed tick, serves the
 * engine modules for scene, light, random numbers, sound, physics and input, holds the sound cues
 * that repeat and is one part of the tick state. A game brings its play modules, its values and its
 * limits.
 */

/* The largest name of a module, a behavior, a cue, an action or an axis in bytes, with its end. */
#define MOTECH_MOA_NAME_BYTES 48u
/* The most arguments of an event. */
#define MOTECH_MOA_ARGS_MAX 8u

/**
 * The plugin.
 * @behavior Holds the runtime, the loaded modules and the attached instances.
 * @invariant It is not safe to call from two threads at once.
 */
typedef struct MoTechMoa MoTechMoa;

/**
 * A move that a script asks for.
 * @behavior Holds an offset from the placed position, a turn and the time of the way.
 * @invariant The numbers come from a script, so the scene checks their range.
 */
typedef struct MoTechMoaTravel {
    float rise_m;
    float run_m;
    float heading_rad;
    float seconds;
} MoTechMoaTravel;

/**
 * The world of the game, behind engine::entity, engine::light and engine::random.
 * @behavior Answers questions about entities and lights and carries out their commands.
 * @invariant Every member is mandatory. A question changes nothing and gives the same answer for
 * the same tick state. What a command changes belongs to the tick state of the game. An id of 0 is
 * no entity, and the id of a removed entity never names a new one.
 */
typedef struct MoTechMoaScene {
    void *self;
    bool (*alive)(void *self, MoaEntity entity);
    bool (*is_player)(void *self, MoaEntity entity);
    bool (*may_act)(void *self, MoaEntity actor, MoaEntity thing);
    bool (*at_goal)(void *self, MoaEntity entity);
    void (*travel)(void *self, MoaEntity entity, const MoTechMoaTravel *way);
    void (*show)(void *self, MoaEntity entity, bool shown);
    MoTechVec3 (*place)(void *self, MoaEntity entity);
    float (*light_level)(void *self, MoaEntity entity, uint32_t group);
    void (*set_light)(void *self, uint32_t group, float level);
    const MoTechSharedRandom *random; /* the record whose step the game advances each tick */
} MoTechMoaScene;

/**
 * The cues of the game, behind engine::sound and the flash of engine::light.
 * @behavior A cue leaves the tick as a MoTechTickEvent of the kind, so on_event of the GameMod gets
 * it once, whatever a rollback runs again. find turns the name of a cue into the value of the
 * event.
 * A cue that repeats sends no event: motech_moa_loops lists it for as long as it plays.
 * @invariant The two kinds differ and serve this plugin alone. A name that find refuses is logged
 * and plays nothing. The entity of the event is the low 32 bits of the id.
 */
typedef struct MoTechMoaCues {
    void *self;
    bool (*find)(void *self, uint32_t kind, const char *cue, uint32_t *value);
    uint32_t sound_kind;
    uint32_t light_kind;
} MoTechMoaCues;

/**
 * The bodies of the game, behind engine::physics.
 * @behavior find names the body of an entity in the world of the state.
 * @invariant The state outlives the plugin. An entity without a body faults the script that asks.
 */
typedef struct MoTechMoaBodies {
    void *self;
    bool (*find)(void *self, MoaEntity entity, MoTechBodyId *body);
    const MoTechPhysicsState *physics;
} MoTechMoaBodies;

/**
 * The controls of the game, behind engine::input.
 * @behavior find gives the input map of the player who controls an entity, or null for none.
 * @invariant The map holds tick inputs alone and belongs to the tick state. An unknown action or
 * axis faults the script that asks.
 */
typedef struct MoTechMoaControls {
    void *self;
    const MoTechInputMap *(*find)(void *self, MoaEntity entity);
} MoTechMoaControls;

/**
 * The settings of a plugin.
 * @behavior Names the host, the joined capability table, the limits and what the game offers.
 * @invariant The prefix, the host, the table, every limit and the scene are mandatory and nothing
 * has a default. Cues, bodies and controls are offered when their find is set, and a module that
 * uses one that is not offered is refused at load.
 */
typedef struct MoTechMoaConfig {
    MoTechTableHeader table;
    const MoTechHost *host;
    const char *capabilities; /* made by motech_moa_capabilities of CMake */
    size_t capabilities_bytes;
    MoaLimits limits;
    uint32_t max_instances;
    uint32_t max_events; /* the most events that the commands of one call may cause */
    uint32_t max_loops;  /* the most sound cues that repeat at one time */
    MoTechMoaScene scene;
    MoTechMoaCues cues;
    MoTechMoaBodies bodies;
    MoTechMoaControls controls;
} MoTechMoaConfig;

/**
 * A compiled module to load.
 * @behavior Holds the bytes of a wasm file and the host modules that the game grants it.
 * @invariant The name is that of the source without its ending and stands in each fault. A grant
 * is a module with its version, such as engine::entity@1.
 */
typedef struct MoTechMoaSource {
    const char *name;
    const void *wasm;
    size_t size;
    const char *const *grants;
    size_t grant_count;
} MoTechMoaSource;

/**
 * Creates the plugin.
 * @behavior Reads the table and binds the engine modules that the config offers.
 * @invariant Returns the refusals of motech_table_check, MOTECH_ERR_INVALID on a missing setting or
 * limits whose saved form passes MOTECH_STATE_PART_MAX_BYTES, MOTECH_ERR_CONTRACT on a missing
 * callback of the scene, MOTECH_ERR_VERSION for a table whose engine part is not that of this
 * plugin, MOTECH_ERR_FORMAT for a bad play module and MOTECH_ERR_NOMEM without memory. The log says
 * why.
 */
[[nodiscard]] int motech_moa_create(const MoTechMoaConfig *config, MoTechMoa **out);
/**
 * Destroys the plugin.
 * @behavior Frees the plugin with every module and instance. A null plugin is ignored.
 * @invariant No event is sent. The plugin is invalid afterwards.
 */
void motech_moa_destroy(MoTechMoa *moa);

/**
 * Binds a query of a play module to a function of the game.
 * @behavior Every later module may use the query. The user pointer goes to the function.
 * @invariant Returns MOTECH_ERR_INVALID for a null argument or a module that is not under play and
 * MOTECH_ERR_NOT_FOUND for a query that the table lacks.
 */
[[nodiscard]] int motech_moa_bind_query(MoTechMoa *moa, const char *module, const char *name,
                                        MoaQuery query, void *user);
/**
 * Binds a command of a play module to a function of the game.
 * @behavior Every later module may use the command. It runs after its handler ended without a
 * fault, and may attach, detach and send.
 * @invariant The refusals are those of motech_moa_bind_query.
 */
[[nodiscard]] int motech_moa_bind_command(MoTechMoa *moa, const char *module, const char *name,
                                          MoaCommand command, void *user);

/**
 * Finds an event of the table.
 * @behavior Returns the number to send it with.
 * @invariant Returns MOTECH_ERR_INVALID for a null argument and MOTECH_ERR_NOT_FOUND for an event
 * that the table lacks.
 */
[[nodiscard]] int motech_moa_event(const MoTechMoa *moa, const char *module, const char *name);

/**
 * Loads a compiled module.
 * @behavior Verifies the module and copies it. The log says why one is refused.
 * @invariant Returns MOTECH_ERR_INVALID for a missing or too large value, MOTECH_ERR_EXISTS for a
 * name or bytes that are loaded already, MOTECH_ERR_FORMAT for a module that the runtime refuses,
 * MOTECH_ERR_CONTRACT inside a handler and MOTECH_ERR_NOMEM without memory.
 */
[[nodiscard]] int motech_moa_load(MoTechMoa *moa, const MoTechMoaSource *source);

/**
 * Attaches a behavior of a module to an entity.
 * @behavior The instance starts with a new state and gets the event start before every other.
 * Inside a command it starts once the handler ended.
 * @invariant Returns MOTECH_ERR_INVALID for a null argument, the entity 0 or a long name,
 * MOTECH_ERR_NOT_FOUND for an unknown module or behavior, MOTECH_ERR_EXISTS when the entity has the
 * behavior and MOTECH_ERR_FULL past max_instances.
 */
[[nodiscard]] int motech_moa_attach(MoTechMoa *moa, const char *module, const char *behavior,
                                    MoaEntity entity);
/**
 * Ends every instance and every repeating cue of an entity. A game calls it when it removes the
 * entity.
 * @behavior The instances get no event any more, not even one that waits.
 * @invariant Returns MOTECH_ERR_INVALID for a null plugin and MOTECH_ERR_NOT_FOUND for an entity
 * without an instance and without a repeating cue.
 */
int motech_moa_detach(MoTechMoa *moa, MoaEntity entity);

/**
 * An event with its arguments.
 * @behavior Names the event by its number and holds one value for each parameter.
 * @invariant count is at most MOTECH_MOA_ARGS_MAX. The values are copied.
 */
typedef struct MoTechMoaEvent {
    int event; /* from motech_moa_event */
    uint32_t count;
    MoaValue args[MOTECH_MOA_ARGS_MAX];
} MoTechMoaEvent;

/**
 * Sends an event to the instances of one entity, or to all for the entity 0.
 * @behavior Runs the handlers by entity and then in the order of attachment. An event that a
 * command sends waits until the running handler ended, and then goes out in the order of the sends,
 * before the next handler of the first event.
 * @invariant Returns MOTECH_ERR_INVALID for a null argument, an unknown event or arguments that do
 * not fit it, and MOTECH_ERR_FULL past max_events, which is also logged. A fault is logged with its
 * code, source line, behavior, event, entity and tick. It stops its instance and is no refusal.
 */
int motech_moa_send(MoTechMoa *moa, MoaEntity entity, const MoTechMoaEvent *event);
/**
 * Sends the event tick to every instance. The GameMod calls it once in each of its ticks.
 * @behavior Takes dt from the exact tick rate of the host.
 * @invariant The refusals are those of motech_moa_send.
 */
int motech_moa_tick(MoTechMoa *moa);

/**
 * Names one field of a script.
 * @behavior Holds the entity, its behavior and the field.
 * @invariant The names outlive the call.
 */
typedef struct MoTechMoaField {
    MoaEntity entity;
    const char *behavior;
    const char *name;
} MoTechMoaField;

/**
 * Reads one state field, for a game rule or a test.
 * @behavior Writes the value. Its bytes are valid until the next call that changes the plugin.
 * @invariant Returns MOTECH_ERR_INVALID for a null argument and MOTECH_ERR_NOT_FOUND when there is
 * no such field.
 */
[[nodiscard]] int motech_moa_field(const MoTechMoa *moa, const MoTechMoaField *field,
                                   MoaValue *out);
/**
 * Counts the attached instances.
 * @behavior Returns the number of instances, those that a fault stopped included.
 * @invariant It is at most max_instances. A null plugin has 0.
 */
[[nodiscard]] uint32_t motech_moa_count(const MoTechMoa *moa);

/**
 * A sound cue that repeats at an entity, from play_loop until stop.
 * @behavior Holds the entity and the value that find of the cues gave for the name.
 * @invariant An entity has each value once. A stopped instance leaves the cues of its entity.
 */
typedef struct MoTechMoaLoop {
    MoaEntity entity;
    uint32_t value;
} MoTechMoaLoop;

/**
 * Lists the sound cues that repeat now. A game reads it after its ticks and after a restore, starts
 * a voice for each new cue and ends the voice of each cue that is gone.
 * @behavior Returns the cues by entity and then by value, and writes their number.
 * @invariant The list is valid until the next call that changes the plugin and holds at most
 * max_loops. A null plugin or count gives a null list, and a null plugin the number 0.
 */
[[nodiscard]] const MoTechMoaLoop *motech_moa_loops(const MoTechMoa *moa, uint32_t *count);

/**
 * Makes the part "moa" of the tick state.
 * @behavior Fills a part that saves, restores and hashes every instance: its entity, its module and
 * behavior, its fields and whether a fault stopped it. It covers every repeating cue too. A restore
 * attaches and detaches as needed and sends no event.
 * @invariant The plugin outlives the part and has the same modules loaded at a save and at its
 * restore, by their bytes. Bytes of another form return MOTECH_ERR_FORMAT and change nothing. A
 * call inside a handler returns MOTECH_ERR_CONTRACT. A null argument returns MOTECH_ERR_INVALID.
 */
[[nodiscard]] int motech_moa_state_part(MoTechMoa *moa, MoTechStatePart *out);

#endif
