#ifndef MOTECH_SIM_H
#define MOTECH_SIM_H

#include <stddef.h>
#include <stdint.h>

#include "motech/participant.h"
#include "motech/plugin.h"
#include "motech/status.h"

/**
 * @module What a title hands to netplay: the simulation callbacks by sync tier, the lag
 * compensation callbacks and the replication schema. A title supplies only the callbacks of the
 * tiers it supports. The header builds as C23 and as C++17.
 */

#ifdef __cplusplus
extern "C" {
#endif

/* The Shared random layer of a simulation, defined in motech/shared_random.h. */
typedef struct MoTechSharedRandom MoTechSharedRandom;

#define MOTECH_SIM_PARTICIPANT_STATE_MAX_BYTES 128u
#define MOTECH_SIM_WORLD_STATE_MAX_BYTES 67108864u
#define MOTECH_SIM_POSE_MAX_BYTES 256u

/**
 * The sync tiers.
 * @behavior LOCKSTEP waits for every command and steps the same world on every machine. PREDICT
 * runs local participants ahead and corrects them from host snapshots. ROLLBACK guesses missing
 * commands and steps the whole world again when a guess was wrong.
 * @invariant A match runs one tier. LOCKSTEP and ROLLBACK need bit equal results on every platform.
 */
typedef enum MoTechSimTier {
    MOTECH_SIM_TIER_LOCKSTEP = 1,
    MOTECH_SIM_TIER_PREDICT = 2,
    MOTECH_SIM_TIER_ROLLBACK = 3
} MoTechSimTier;

/**
 * The capability bits of a simulation.
 * @behavior Each bit declares that the callbacks of the same name are set.
 * @invariant LOCKSTEP needs STEP_WORLD and HASH_WORLD. PREDICT needs STEP_WORLD, STEP_MOVE,
 * PARTICIPANT_STATE and SHARED_RANDOM. ROLLBACK needs STEP_WORLD, HASH_WORLD, WORLD_STATE and
 * SHARED_RANDOM.
 */
typedef enum MoTechSimCaps : uint32_t {
    MOTECH_SIM_CAP_STEP_WORLD = 1,
    MOTECH_SIM_CAP_HASH_WORLD = 2,
    MOTECH_SIM_CAP_STEP_MOVE = 4,
    MOTECH_SIM_CAP_PARTICIPANT_STATE = 8,
    MOTECH_SIM_CAP_WORLD_STATE = 16,
    MOTECH_SIM_CAP_SHARED_RANDOM = 32
} MoTechSimCaps;

/**
 * The input of one world step.
 * @behavior Gives the tick, the mask of live participants and one command per participant id.
 * @invariant cmds holds MOTECH_PARTICIPANT_MAX entries and an entry outside the mask is zeroed. The
 * record names no controller, no peer and no bot, so a title cannot treat a bot in another way.
 */
typedef struct MoTechSimInput {
    uint64_t tick;
    uint64_t participants;
    const MoTechMoveCmd *cmds;
} MoTechSimInput;

/**
 * The simulation callbacks of a title. Each returns MOTECH_OK or a negative status that ends the
 * match.
 * @behavior step_world runs one whole tick, moves the shared random record one step at its top and
 * runs the same move code as step_move for each participant. hash_world digests the state that must
 * match between machines. step_move is the shared move step: it applies one command to one
 * participant state and reads the world only for collision. participant_save and participant_load
 * copy one participant out of and into the world. world_save and world_load copy everything that
 * step_world reads or writes. shared_random returns the record that lives inside the world.
 * @invariant No callback receives the controller kind of a participant. No callback renders, plays
 * sound or reads a clock. Participant states and world states are canonical bytes, little endian
 * and without padding, and world_save includes the 24 byte form of the shared random record.
 * step_move passes cmd->tick as the step of its keyed draws and never moves the shared random
 * record. A slot whose capability bit is clear is nullptr.
 */
typedef struct MoTechSimOps {
    MoTechTableHeader table;
    void *self;
    uint32_t capabilities;            /* MoTechSimCaps bits */
    uint32_t participant_state_bytes; /* 1 to the maximum, 0 without the capability */
    uint64_t world_state_bytes;       /* 1 to the maximum, 0 without the capability */
    int (*step_world)(void *self, const MoTechSimInput *input);
    int (*hash_world)(void *self, uint64_t *out);
    int (*step_move)(void *self, MoTechParticipantId participant, const MoTechMoveCmd *cmd,
                     void *state);
    int (*participant_save)(void *self, MoTechParticipantId participant, void *state);
    int (*participant_load)(void *self, MoTechParticipantId participant, const void *state);
    int (*world_save)(void *self, void *state);
    int (*world_load)(void *self, const void *state);
    MoTechSharedRandom *(*shared_random)(void *self);
} MoTechSimOps;

/**
 * Checks the simulation table for one tier.
 * @behavior Returns MOTECH_OK when the table can run the tier.
 * @invariant Returns the refusals of motech_table_check, MOTECH_ERR_INVALID on an unknown tier,
 * MOTECH_ERR_UNSUPPORTED on a missing capability of the tier and MOTECH_ERR_CONTRACT when a bit,
 * its slots and its state size disagree. No callback runs.
 */
[[nodiscard]] int motech_sim_ops_check(const MoTechSimOps *ops, uint32_t tier);

/**
 * The lag compensation callbacks of a title, used on the host for hitscan only.
 * @behavior capture copies the hit volumes of a participant into an opaque pose. shift moves the
 * live hit volumes to a blend of two poses, `fraction` 1/256 steps from `older` to `newer`. restore
 * puts the pose of the present back.
 * @invariant Every shift is followed by the restore of the same participant within the same step.
 * The callbacks change hit volumes and nothing else. pose_bytes is from 1 to
 * MOTECH_SIM_POSE_MAX_BYTES. Every slot is mandatory.
 */
typedef struct MoTechLagOps {
    MoTechTableHeader table;
    void *self;
    uint32_t pose_bytes;
    uint32_t reserved;
    int (*capture)(void *self, MoTechParticipantId participant, void *pose);
    int (*shift)(void *self, MoTechParticipantId participant, const void *older, const void *newer,
                 uint32_t fraction);
    int (*restore)(void *self, MoTechParticipantId participant, const void *present);
} MoTechLagOps;

/**
 * Checks the lag compensation table.
 * @behavior Returns MOTECH_OK when the prefix, the pose size and every callback are right.
 * @invariant Returns the refusals of motech_table_check, or MOTECH_ERR_CONTRACT. No callback runs.
 */
[[nodiscard]] int motech_lag_ops_check(const MoTechLagOps *ops);

#define MOTECH_ENTITY_MAX 1024u
#define MOTECH_ENTITY_CLASS_MAX 64u
#define MOTECH_ENTITY_FIELD_MAX 64u
#define MOTECH_ENTITY_STATE_MAX_BYTES 512u
#define MOTECH_LOG_ENTRY_MAX_BYTES 65000u
#define MOTECH_LOG_BASELINE_MAX_BYTES 4194304u

/**
 * How a snapshot carries one field.
 * @behavior UINT and SINT send the low bits of a 32 bit integer. FLOAT sends the 32 bits of a
 * float. RANGE sends a float from min to max in equal steps. TURN sends the high bits of a 32 bit
 * angle.
 * @invariant bits is from 1 to 32, and is 32 for FLOAT. A UINT, a SINT or a RANGE value outside
 * what its bits hold is an error of the title and is refused, never clamped.
 */
typedef enum MoTechFieldKind {
    MOTECH_FIELD_UINT = 1,
    MOTECH_FIELD_SINT,
    MOTECH_FIELD_FLOAT,
    MOTECH_FIELD_RANGE,
    MOTECH_FIELD_TURN
} MoTechFieldKind;

/**
 * One field of an entity state.
 * @behavior Places a 4 byte value at an offset and tells the encoder how to send it.
 * @invariant offset is a multiple of 4 and the value ends inside the state. min and max are finite
 * with min below max for RANGE and are 0 for every other kind.
 */
typedef struct MoTechFieldDef {
    uint16_t offset;
    uint8_t kind; /* MoTechFieldKind */
    uint8_t bits;
    float min;
    float max;
} MoTechFieldDef;

/**
 * The replicated layout of one entity class.
 * @behavior Lists the fields of a state record. The class id is the index in the class table.
 * @invariant field_count is from 1 to MOTECH_ENTITY_FIELD_MAX and state_bytes is a multiple of 4 up
 * to MOTECH_ENTITY_STATE_MAX_BYTES. Both sides of a match hold the same table.
 */
typedef struct MoTechEntityClass {
    const MoTechFieldDef *fields;
    uint16_t field_count;
    uint16_t state_bytes;
    uint32_t reserved;
} MoTechEntityClass;

/**
 * The identity of one live entity.
 * @behavior Names the id, the spawn generation and the class.
 * @invariant id is below MOTECH_ENTITY_MAX. A reused id gets a new generation, so a new entity
 * never blends with an old one.
 */
typedef struct MoTechEntityRef {
    uint16_t id;
    uint8_t generation;
    uint8_t entity_class;
} MoTechEntityRef;

/**
 * The replication callbacks of a title. The first three run on the host, log_apply and
 * baseline_load run on a client, and baseline_save runs on the host.
 * @behavior gather writes the live entities in rising id order and returns their count or a
 * negative status. read writes the state of one entity. priority rates one entity for one viewer,
 * where 0 hides it and 255 is most urgent. log_apply applies one entry of the world log.
 * baseline_save writes the sum of all log entries so far and its size, and baseline_load replaces
 * the world changes with it.
 * @invariant priority runs once per viewing seat and the peer uses the highest result, so a peer
 * gets one snapshot for all its seats. Log entries apply once each in order. baseline_save returns
 * MOTECH_ERR_FULL when the capacity is too small. Every slot is mandatory.
 */
typedef struct MoTechReplicationOps {
    MoTechTableHeader table;
    void *self;
    const MoTechEntityClass *classes;
    uint32_t class_count; /* 1 to MOTECH_ENTITY_CLASS_MAX */
    uint32_t reserved;
    int (*gather)(void *self, MoTechEntityRef *out, uint32_t capacity);
    int (*read)(void *self, const MoTechEntityRef *entity, void *state);
    uint8_t (*priority)(void *self, const MoTechEntityRef *entity, MoTechParticipantId viewer);
    int (*log_apply)(void *self, uint32_t kind, const void *data, size_t size);
    int (*baseline_save)(void *self, void *data, size_t capacity, size_t *size);
    int (*baseline_load)(void *self, const void *data, size_t size);
} MoTechReplicationOps;

/**
 * Checks the replication table with every class and field.
 * @behavior Returns MOTECH_OK when the prefix, the callbacks and the schema are right.
 * @invariant Returns the refusals of motech_table_check, or MOTECH_ERR_CONTRACT. No callback runs.
 */
[[nodiscard]] int motech_replication_ops_check(const MoTechReplicationOps *ops);
/**
 * Digests the schema, for the match digest of the handshake.
 * @behavior Writes the SHA-256 of every class and field in canonical form.
 * @invariant Equal schemas give equal digests on every platform. The table must pass
 * motech_replication_ops_check and `out` must not be null.
 */
void motech_replication_digest(const MoTechReplicationOps *ops, uint8_t out[32]);

#ifdef __cplusplus
}
#endif

#endif
