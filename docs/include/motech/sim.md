<!-- motech:generated, do not edit by hand -->
[Prev](safety.md) | [Up](../../Home.md) | [Next](status.md)

# sim

What a title hands to netplay: the simulation callbacks by sync tier, the lag compensation callbacks and the replication schema. A title supplies only the callbacks of the tiers it supports. A callback MUST NOT render, play sound or read a clock.

- Module: `sim`
- Header: `include/motech/sim.h`

## Types

- `MoTechSimTier`: `LOCKSTEP` waits for every command and steps the same world on every machine. `PREDICT` runs local participants ahead and corrects them from host snapshots. `ROLLBACK` guesses missing commands and steps the whole world again when a guess was wrong.
- `MoTechSimCaps`: Each bit declares that the callbacks of the same name are set. WORLD_STATE declares the state set.
- `MoTechSimInput`: Gives the tick, the mask of live participants and one command per participant id.
- `MoTechSimOps`: step_world runs one whole tick and moves the shared random record one step at its top. It runs the same move code as step_move for each participant. step_move is the shared move step: it applies one command to one participant state and reads the world only for collision. participant_save and participant_load copy one participant out of and into the world. `state` is the same kind of set that a GameMod gives the engine: its parts save, restore and hash everything that step_world reads or writes. shared_random returns the record that lives inside the world.
- `MoTechLagOps`: capture copies the hit volumes of a participant into an opaque pose. shift moves the live hit volumes to a blend of two poses, `fraction` 1/256 steps from `older` to `newer`. restore puts the pose of the present back.
- `MoTechFieldKind`: `UINT` and `SINT` send the low bits of a 32 bit integer. `FLOAT` sends the 32 bits of a float. `RANGE` sends a float from min to max in equal steps. `TURN` sends the high bits of a 32 bit angle.
- `MoTechFieldDef`: Places a 4 byte value at an offset and tells the encoder how to send it.
- `MoTechEntityClass`: Lists the fields of a state record. The class id is the index in the class table.
- `MoTechEntityRef`: Names the id, the spawn generation and the class.
- `MoTechReplicationOps`: gather writes the live entities in rising id order and returns their count or a negative status. read writes the state of one entity. priority rates one entity for one viewer, where 0 hides it and 255 is most urgent. log_apply applies one entry of the world log. baseline_save writes the sum of all log entries so far and its size, and baseline_load replaces the world changes with it.

## Functions

- `motech_sim_ops_check`: Returns MOTECH_OK when the table can run the tier.
- `motech_lag_ops_check`: Returns MOTECH_OK when the prefix, the pose size and every callback are right.
- `motech_replication_ops_check`: Returns MOTECH_OK when the prefix, the callbacks and the schema are right.
- `motech_replication_digest`: Writes the SHA-256 of every class and field in canonical form.

---

## Related

- Module: `sim`
- Uses:
  - [safety](safety.md)
  - [status](status.md)
  - [plugin](../../src/core/plugin.md)
  - [state](../../src/core/state.md)
  - [participant](../../src/participant/participant.md)
- Used By:
  - [conformance](../../src/core/conformance.md)
  - [rollback](../../src/rollback/rollback.md)
  - [session](../../src/session/session.md)
  - [replication](../../src/sim/replication.md)
  - [sim_ops](../../src/sim/sim_ops.md)
