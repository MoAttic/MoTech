<!-- motech:generated, do not edit by hand -->
[Prev](text.md) | [Up](../../Home.md) | [Next](../cursor/cursor.md)

# tick

One tick of the engine: its inputs, its events, its state, the pause and the single step. A tick is a pure step from the prior state, the tick inputs and the seed to the next state. A tick MUST NOT read a clock, a pointer value, a thread order or a file order.

- Module: `core`
- Header: `include/motech/tick.h`
- Source: `src/core/tick.c`

## Types

- `MoTechTickInputKind`: `EVENT` is a key, an axis or a motion. `COMMAND` is a console statement whose command changes the simulation. `CVAR` is the name of a simulation cvar, one space and its new value.
- `MoTechTickInput`: Holds an input event or a text, by its kind.
- `MoTechTickEvent`: Names the tick, a kind and values that the game defines, and a place in the world.
- `MoTechTickRecorderFn`: Is called after the tick with its number and its inputs, so a replay can hold them.

## Functions

- `motech_engine_run_tick`: Applies the inputs in order, runs the tick of the GameMod and delivers its new events. The waiting inputs, the pause, the loop time and the picture stay as they are.
- `motech_engine_set_recorder`: Hands the inputs of every later tick to the recorder.
- `motech_engine_set_paused`: Stops every tick from the next advance on. The picture still draws, with the alpha of the moment of the pause.
- `motech_engine_paused`: Returns true while the engine is paused.
- `motech_engine_step`: Pauses the engine, then runs one tick with the inputs that wait.
- `motech_engine_state`: Writes a set with the part "engine" first and the parts of the GameMod after it. The functions of motech/state.h save, restore and hash it. Rollback, rewind and savestate all use it.
- `motech_engine_forget_events`: Makes the next event of every tick count as new.

---

## Related

- Module: `core`
- Uses:
  - [status](../../include/motech/status.md)
  - [vec3](../../include/motech/vec3.md)
  - [profiler](profiler.md)
  - [state](state.md)
  - [text](text.md)
  - [input](../input/input.md)
- Used By:
  - [conformance_proof](conformance_proof.md)
  - [engine](engine.md)
