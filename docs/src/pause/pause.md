<!-- motech:generated, do not edit by hand -->
[Prev](../participant/replay.md) | [Up](../../Home.md) | [Next](../physics/debris.md)

# pause

The pause of a game as separate facts: why it paused, whether the simulation clock stops, whether gameplay sound holds, whether rumble may run and whether the pointer is free. One thread owns the pause. It MUST show it to other threads as whole copies, such as through a mailbox of motech/mailbox.h. The pause is no part of the tick state.

- Module: `pause`
- Header: `include/motech/pause.h`
- Source: `src/pause/pause.c`

## Types

- `MoTechPauseReason`: Names one local reason. The reasons of a pause are a set of these bits.
- `MoTechPauseSession`: Says whether this machine alone owns the simulation clock.
- `MoTechPause`: Holds the reasons, the session, the single steps asked for, the step count at which the running freeze began and how often rumble was cut.
- `MoTechPauseOutputs`: Holds one decision for the screen, the simulation, the sound, the pad and the pointer.

## Functions

- `motech_pause_init`: Sets the session and clears the reasons and the counts.
- `motech_pause_set`: Sets the bit of the reason. A freeze that begins drops the steps asked for earlier, and rumble that stops counts one cut.
- `motech_pause_set_session`: Changes the session and keeps the reasons, so a solo game that was paused freezes.
- `motech_pause_outputs`: Any reason holds gameplay sound, stops rumble and releases the pointer. A menu, the console or the toggle opens the overlay. Only a solo game with a reason freezes the simulation.
- `motech_pause_step`: Counts one step that the simulation thread takes with motech_pause_take_step.
- `motech_pause_take_step`: Returns true once for each step of the running freeze, and the caller runs one tick.
- `motech_pause_take_rumble_cut`: Returns true once when rumble was cut since the last call, and the caller sends zero to the pad. A cut between two calls is seen even when the game has resumed.

---

## Related

- Module: `pause`
- Uses:
  - [safety](../../include/motech/safety.md)
  - [status](../../include/motech/status.md)
- Used By: none
