#ifndef MOTECH_PARTICIPANT_H
#define MOTECH_PARTICIPANT_H

#include <stddef.h>
#include <stdint.h>

#include "motech/plugin.h"
#include "motech/safety.h"
#include "motech/status.h"

/**
 * @module Participants, the 32 byte move command and the controllers that fill it. A peer is one
 * network connection, a seat is one local human on a peer and a participant is one actor that
 * commands drive. A local human, a remote peer, a bot and a recorded demo fill the same command, so
 * the simulation cannot tell them apart. A reader MUST refuse a command with an unknown flag bit.
 */

typedef uint8_t MoTechParticipantId; /* 0 to MOTECH_PARTICIPANT_MAX - 1 */

#define MOTECH_PARTICIPANT_MAX 64u
#define MOTECH_PARTICIPANT_NONE 0xffu
#define MOTECH_PEER_SEATS_MAX MOTECH_PARTICIPANT_MAX /* one machine may seat a whole match */
#define MOTECH_PEER_SLOT_NONE 0xffu
#define MOTECH_MOVE_CMD_AXES 4u
#define MOTECH_MOVE_CMD_TITLE_BYTES 4u
#define MOTECH_MOVE_CMD_BYTES 32u
#define MOTECH_TICK_FRACTIONS 256u

/**
 * A point in simulated time: a tick and a fraction of the step that follows it.
 * @behavior Names the time at which a seat viewed remote participants, or a rewind target.
 * @invariant fraction counts 1/256 steps and is below MOTECH_TICK_FRACTIONS. reserved is 0.
 */
typedef struct MoTechTickTime {
    uint64_t tick;
    uint32_t fraction;
    uint32_t reserved;
} MoTechTickTime;

/**
 * The flag bits of a move command.
 * @behavior MOTECH_MOVE_TIMED marks a command whose action_fraction holds the instant of an action.
 * @invariant Every other bit is 0 in ABI 1.0 and a reader refuses a command that sets one.
 */
typedef enum MoTechMoveFlags : uint32_t { MOTECH_MOVE_TIMED = 1 } MoTechMoveFlags;

/**
 * The input of one participant for one tick.
 * @behavior Holds generic buttons, axes and view angles. Each title defines its own button bits,
 * axis use, impulse values and title bytes. An action that needs its exact instant, such as a
 * parry, a kick or a photo finish, sets action_fraction. It counts the 1/256 steps of the sampling
 * interval of this tick that had passed when the input arrived. yaw and pitch then hold the view of
 * that same instant.
 * @invariant The record is 32 bytes with no padding. tick is the low 32 bits of the tick the
 * command drives. yaw and pitch count 1/2^32 turns. They are the aim. A title whose hull turns
 * apart from its turret keeps the heading of the hull in its state. action_fraction serves the view
 * and the rewind only: it never moves a participant, never orders two commands and is 0 without
 * MOTECH_MOVE_TIMED. seat is the seat index within the sending peer and reads 0 in every command
 * handed to a simulation.
 */
typedef struct MoTechMoveCmd {
    uint32_t tick;
    uint32_t buttons;
    int16_t axes[MOTECH_MOVE_CMD_AXES];
    uint32_t yaw;
    uint32_t pitch;
    uint8_t impulse;
    uint8_t action_fraction;
    uint8_t flags;
    uint8_t seat;
    uint8_t title[MOTECH_MOVE_CMD_TITLE_BYTES];
} MoTechMoveCmd;

static_assert(sizeof(MoTechMoveCmd) == MOTECH_MOVE_CMD_BYTES, "a move command is 32 bytes");

/**
 * Writes a move command in its canonical form.
 * @behavior Writes 32 bytes: the members in declaration order, each little endian.
 * @invariant Equal commands give equal bytes on every platform. A null argument writes nothing.
 */
void motech_move_cmd_write(const MoTechMoveCmd *cmd, uint8_t bytes[MOTECH_MOVE_CMD_BYTES]);
/**
 * Reads a move command from its canonical form.
 * @behavior Reverses motech_move_cmd_write.
 * @invariant A null argument returns MOTECH_ERR_INVALID. A size other than 32, an unknown flag bit,
 * a seat at or above MOTECH_PEER_SEATS_MAX or an action_fraction without MOTECH_MOVE_TIMED returns
 * MOTECH_ERR_FORMAT. A refusal writes nothing.
 */
[[nodiscard]] int motech_move_cmd_read(const void *bytes, size_t size, MoTechMoveCmd *out);
/**
 * Builds the stand in for a command that did not arrive in time.
 * @behavior Copies buttons, axes, angles and title bytes of `last` and sets the tick. The impulse,
 * the timed flag and the action fraction become 0, so a repeat never acts or switches twice.
 * @invariant The host and a guessing peer build the same bytes from the same last command. A null
 * `last` gives a neutral command. A null `out` writes nothing.
 */
void motech_move_cmd_repeat(const MoTechMoveCmd *last, uint64_t tick, MoTechMoveCmd *out);
/**
 * Widens a tick number of the wire.
 * @behavior Returns the 64 bit tick nearest to `reference` whose low 32 bits are `wire`.
 * @invariant The result is exact while both ticks are less than 2^31 apart. It never wraps below 0
 * or past the last 64 bit tick.
 */
[[nodiscard]] uint64_t motech_tick_expand(uint64_t reference, uint32_t wire);
/**
 * The time a participant was viewing when it acted.
 * @behavior Takes the view time at the end of the sampling interval of `newest_tick`. It moves that
 * back by the ticks between the command and `newest_tick`, then by the part of the interval that
 * followed the action.
 * @invariant Returns MOTECH_ERR_INVALID on a null argument, on a command without MOTECH_MOVE_TIMED
 * or with an unknown flag bit, on a view fraction at or above MOTECH_TICK_FRACTIONS and on a
 * command newer than `newest_tick`. The result is clamped at tick 0.
 */
[[nodiscard]] int motech_action_view_time(const MoTechMoveCmd *cmd, const MoTechTickTime *view,
                                          uint64_t newest_tick, MoTechTickTime *out);

/**
 * The kinds of controller.
 * @behavior Names the source of the commands of a participant for the scoreboard and the menus.
 * @invariant The kind never reaches the simulation, the state hash or a snapshot of an entity. Any
 * kind can take over from any other and motech_conformance_controllers proves it.
 */
typedef enum MoTechControllerKind {
    MOTECH_CONTROLLER_LOCAL_HUMAN = 1,
    MOTECH_CONTROLLER_BOT_AI,
    MOTECH_CONTROLLER_REMOTE_NET,
    MOTECH_CONTROLLER_REPLAY_DEMO
} MoTechControllerKind;

/**
 * The source of the commands of one participant.
 * @behavior fill writes the command of a participant for a tick and returns MOTECH_OK. It returns
 * MOTECH_ERR_NOT_FOUND when it has none, and the caller then repeats the last command.
 * @invariant fill runs at most once per participant and tick, on the machine that owns the
 * controller, and never during a resimulation. It runs outside the world step, so a bot takes its
 * random numbers from keyed draws on the tick and its participant id. No fill draws from the
 * authority stream, which only code inside the world step may move. A fill may read the world and
 * never writes it, so the command is the only way in. A change of controller therefore leaves every
 * other sequence unchanged.
 */
typedef struct MoTechController {
    MoTechTableHeader table;
    void *self;
    uint32_t kind;
    int (*fill)(void *self, MoTechParticipantId participant, uint64_t tick, MoTechMoveCmd *out);
} MoTechController;

/**
 * One actor of the match.
 * @behavior Maps a participant to the peer and seat that drive it and names its controller kind.
 * @invariant peer is the slot of a peer in the session, 0 for the host, and MOTECH_PEER_SLOT_NONE
 * for a replay. A bot belongs to the host. Several participants may share a peer, and only those of
 * kind LOCAL_HUMAN or REMOTE_NET use a seat.
 */
typedef struct MoTechParticipant {
    MoTechParticipantId id;
    uint8_t controller; /* MoTechControllerKind */
    uint8_t peer;
    uint8_t seat;
} MoTechParticipant;

/**
 * The participants of one match on one machine.
 * @behavior Holds up to 64 records, each with its controller.
 * @invariant Participant ids are unique. No count of seats, viewports or peers limits it.
 */
typedef struct MoTechParticipants MoTechParticipants;

/**
 * Creates an empty set.
 * @behavior Returns a set with no participant, or nullptr on failure.
 * @invariant The caller destroys the set exactly once.
 */
[[nodiscard]] MOTECH_NULLABLE(MoTechParticipants *) motech_participants_create(void);
/**
 * Destroys a set.
 * @behavior Frees the set. The controllers stay with their owners. A null set is ignored.
 * @invariant No controller callback runs.
 */
void motech_participants_destroy(MoTechParticipants *participants);
/**
 * Adds a participant.
 * @behavior Stores the record with a copy of the controller table.
 * @invariant A null argument, an id or seat out of range, a kind that differs from the kind of the
 * controller or a null fill returns MOTECH_ERR_INVALID. A used id returns MOTECH_ERR_EXISTS. A bad
 * size prefix returns the refusal of motech_table_check. A refusal changes nothing.
 */
[[nodiscard]] int motech_participants_add(MoTechParticipants *participants,
                                          const MoTechParticipant *record,
                                          const MoTechController *controller);
/**
 * Removes a participant.
 * @behavior Frees its id and drops its pending swap.
 * @invariant An unknown id returns MOTECH_ERR_NOT_FOUND.
 */
[[nodiscard]] int motech_participants_remove(MoTechParticipants *participants,
                                             MoTechParticipantId id);
/**
 * Hands a participant to another controller, as when a bot replaces a friend who dropped.
 * @behavior The new record and controller take effect at the start of `tick`. A later call for the
 * same id replaces a swap that is still pending.
 * @invariant The id, the last command and the state of the participant stay. The refusals are those
 * of motech_participants_add, with MOTECH_ERR_NOT_FOUND for an unknown id. A tick that was already
 * filled returns MOTECH_ERR_INVALID.
 */
[[nodiscard]] int motech_participants_swap(MoTechParticipants *participants,
                                           const MoTechParticipant *record,
                                           const MoTechController *controller, uint64_t tick);
/**
 * Finds a participant.
 * @behavior Returns its current record, or nullptr when the id is free.
 * @invariant The result stays valid until the next add, remove, swap or fill.
 */
[[nodiscard]] MOTECH_NULLABLE(const MoTechParticipant *)
    motech_participants_find(const MoTechParticipants *participants MOTECH_BORROWED,
                             MoTechParticipantId id);
/**
 * The ids in use.
 * @behavior Returns a mask with bit n set when participant n exists.
 * @invariant A null set gives 0.
 */
[[nodiscard]] uint64_t motech_participants_mask(const MoTechParticipants *participants);
/**
 * Collects the commands of one tick.
 * @behavior Applies the swaps due at `tick`, then calls fill of each controller once in rising id
 * order. It writes cmds[id] with the tick set and the seat cleared. A controller without a command
 * gives the repeat of the last one and sets its bit in `repeated`.
 * @invariant `cmds` holds MOTECH_PARTICIPANT_MAX entries and an entry of a free id is zeroed. Ticks
 * must rise from call to call, or the call returns MOTECH_ERR_INVALID and runs no controller. A
 * command with an unknown flag bit, or with an action_fraction without MOTECH_MOVE_TIMED, returns
 * MOTECH_ERR_FORMAT. It is not written to `cmds` and is never repeated. Any other controller
 * failure is returned as is.
 */
[[nodiscard]] int motech_participants_fill(MoTechParticipants *participants, uint64_t tick,
                                           MoTechMoveCmd cmds[MOTECH_PARTICIPANT_MAX],
                                           uint64_t *repeated);

/**
 * The recorded commands of one participant.
 * @behavior Views `count` canonical 32 byte commands for consecutive ticks from first_tick on.
 * @invariant The bytes are owned by the caller and outlive the controller built from them.
 */
typedef struct MoTechReplayTrack {
    const uint8_t *bytes;
    size_t count;
    uint64_t first_tick;
} MoTechReplayTrack;

/**
 * Builds the REPLAY_DEMO controller of a track.
 * @behavior Writes a controller that feeds the commands of the track by tick.
 * @invariant A tick outside the track gives MOTECH_ERR_NOT_FOUND and a stored command whose tick
 * disagrees with its place gives MOTECH_ERR_FORMAT. A null argument, null bytes with a count and a
 * count whose bytes do not fit in size_t return MOTECH_ERR_INVALID.
 */
[[nodiscard]] int motech_replay_controller(const MoTechReplayTrack *track, MoTechController *out);

#endif
