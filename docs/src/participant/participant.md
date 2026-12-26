<!-- motech:generated, do not edit by hand -->
[Prev](move_cmd.md) | [Up](../../Home.md) | [Next](replay.md)

# participant

Participants, the 32 byte move command and the controllers that fill it. A peer is one network connection, a seat is one local human on a peer and a participant is one actor that commands drive. A local human, a remote peer, a bot and a recorded demo fill the same command, so the simulation cannot tell them apart. A reader MUST refuse a command with an unknown flag bit.

- Module: `participant`
- Header: `include/motech/participant.h`
- Source: `src/participant/participant.c`

## Types

- `MoTechTickTime`: Names the time at which a seat viewed remote participants, or a rewind target.
- `MoTechMoveFlags`: MOTECH_MOVE_TIMED marks a command whose action_fraction holds the instant of an action.
- `MoTechMoveCmd`: Holds generic buttons, axes and view angles. Each title defines its own button bits, axis use, impulse values and title bytes. An action that needs its exact instant, such as a parry, a kick or a photo finish, sets action_fraction. It counts the 1/256 steps of the sampling interval of this tick that had passed when the input arrived. yaw and pitch then hold the view of that same instant.
- `MoTechControllerKind`: Names the source of the commands of a participant for the scoreboard and the menus.
- `MoTechController`: fill writes the command of a participant for a tick and returns MOTECH_OK. It returns MOTECH_ERR_NOT_FOUND when it has none, and the caller then repeats the last command.
- `MoTechParticipant`: Maps a participant to the peer and seat that drive it and names its controller kind.
- `MoTechParticipants`: Holds up to 64 records, each with its controller.
- `MoTechReplayTrack`: Views `count` canonical 32 byte commands for consecutive ticks from first_tick on.

## Functions

- `motech_move_cmd_write`: Writes 32 bytes: the members in declaration order, each little endian.
- `motech_move_cmd_read`: Reverses motech_move_cmd_write.
- `motech_move_cmd_repeat`: Copies buttons, axes, angles and title bytes of `last` and sets the tick. The impulse, the timed flag and the action fraction become 0, so a repeat never acts or switches twice.
- `motech_tick_expand`: Returns the 64 bit tick nearest to `reference` whose low 32 bits are `wire`.
- `motech_action_view_time`: Takes the view time at the end of the sampling interval of `newest_tick`. It moves that back by the ticks between the command and `newest_tick`, then by the part of the interval that followed the action.
- `motech_participants_create`: Returns a set with no participant, or nullptr on failure.
- `motech_participants_destroy`: Frees the set. The controllers stay with their owners. A null set is ignored.
- `motech_participants_add`: Stores the record with a copy of the controller table.
- `motech_participants_remove`: Frees its id and drops its pending swap.
- `motech_participants_swap`: The new record and controller take effect at the start of `tick`. A later call for the same id replaces a swap that is still pending.
- `motech_participants_find`: Returns its current record, or nullptr when the id is free.
- `motech_participants_mask`: Returns a mask with bit n set when participant n exists.
- `motech_participants_fill`: Applies the swaps due at `tick`, then calls fill of each controller once in rising id order. It writes cmds[id] with the tick set and the seat cleared. A controller without a command gives the repeat of the last one and sets its bit in `repeated`.
- `motech_replay_controller`: Writes a controller that feeds the commands of the track by tick.

---

## Related

- Module: `participant`
- Uses:
  - [safety](../../include/motech/safety.md)
  - [status](../../include/motech/status.md)
  - [plugin](../core/plugin.md)
- Used By:
  - [sim](../../include/motech/sim.md)
  - [conformance](../core/conformance.md)
  - [move_cmd](move_cmd.md)
  - [replay](replay.md)
  - [rollback](../rollback/rollback.md)
  - [session](../session/session.md)
