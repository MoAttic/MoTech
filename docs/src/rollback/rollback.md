<!-- motech:generated, do not edit by hand -->
[Prev](lag.md) | [Up](../../Home.md) | [Next](../seat/seat.md)

# rollback

Layer 3 of netplay: one preallocated tick ring and the pose ring for lag compensation. The tick ring steps a title through its simulation callbacks in the Lockstep, Predict or Rollback tier. It knows no session and no transport. The caller moves commands, host states and hashes between this layer and the session. The caller MUST reset a ring before any other call.

- Module: `rollback`
- Header: `include/motech/rollback.h`
- Source: `src/rollback/rollback.c`

## Types

- `MoTechRollbackConfig`: Selects the tier, the rate, the side and the bounds of the ring. `authority` is 1 on the host of a Predict match and on every machine of a Lockstep or Rollback match, and 0 on a Predict client. `lag` with `lag_ticks` and `lag_cap_us` turns lag compensation on for a Predict host.
- `MoTechRollback`: Holds commands, states and poses of the last history_ticks ticks.
- `MoTechCorrection`: Gives the predicted state before the last correction and the state after it at the same tick. The weight of the old one falls from 1 to 0 over blend_us.
- `MoTechRollbackStats`: Counts steps, resimulated steps, corrections, repeated commands, refused late commands, waits and rewinds that hit the cap.

## Functions

- `motech_rollback_create`: Checks the config and the tables and writes a ring that waits for its first reset.
- `motech_rollback_destroy`: Frees the ring. A null ring is ignored.
- `motech_rollback_reset`: Drops all history and makes `tick` the next tick to step. The world is taken as it stands.
- `motech_rollback_set_participants`: Stores the mask of live participants and the mask of those driven on this machine.
- `motech_rollback_store`: Clears the seat of the stored copy. In `ROLLBACK` a command that differs from the guess of a stepped tick marks that tick for resimulation at the next advance. A host in `PREDICT` never steps a past tick again, so a late command is refused there.
- `motech_rollback_advance`: Returns 1 after a step and 0 when the tick waits. `LOCKSTEP` waits until every live participant has a command. A `PREDICT` host and `ROLLBACK` repeat the last command of a participant that has none. `ROLLBACK` first resimulates from the oldest marked tick. It waits when the oldest unconfirmed tick is resim_ticks old. A `PREDICT` client runs step_move for each local participant and never runs step_world. A `PREDICT` host captures the poses after its step.
- `motech_rollback_tick`: Returns the tick that the next successful advance runs.
- `motech_rollback_confirmed_tick`: Writes the last stepped tick whose commands were all received.
- `motech_rollback_commands`: Writes one command per participant id, the mask of received commands and the mask of repeats that stand in for missing ones.
- `motech_rollback_reconcile`: Compares the host state after `tick` with the stored prediction byte by byte. On a difference it takes the host state, runs step_move for the later stored commands and loads the result into the world. Returns 1 after a correction and 0 when the prediction was right.
- `motech_rollback_correction`: Writes the correction of a local participant for the picture, `alpha` of a step after the last tick.
- `motech_rollback_hash`: Writes the total of motech_state_hash after a stepped and confirmed tick.
- `motech_rollback_rewind`: Limits `view` to the lag cap and to the pose ring and writes the time it used. It shifts every live participant other than the shooter to that time.
- `motech_rollback_restore`: Runs restore for each participant that the last rewind shifted.
- `motech_rollback_stats`: Writes the counters of the ring.

---

## Related

- Module: `rollback`
- Uses:
  - [sim](../../include/motech/sim.md)
  - [status](../../include/motech/status.md)
  - [plugin](../core/plugin.md)
  - [shared_random](../core/shared_random.md)
  - [participant](../participant/participant.md)
- Used By:
  - [conformance](../core/conformance.md)
