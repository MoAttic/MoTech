# MoA script plugin

Runs the behavior of a game from [MoA](https://github.com/MoAttic/MoA) scripts. A script is a sandboxed WebAssembly module, so a mod can add a lift, a trigger or an item without native code. A game never needs this plugin, and the engine does not know it.

## Use

1. Write one JSON file for each play module of the game and join them to the engine modules in CMake. The `moa` command, the editor and the plugin all read the result.

```cmake
motech_moa_capabilities(${package}/moa.capabilities.json play/mechanism.json play/items.json)
```

2. Create the plugin in `init` of the GameMod, bind the play modules, load the modules and attach them.

```c
MoTechMoa *moa = nullptr;
int rc = motech_moa_create(&config, &moa);
rc = motech_moa_bind_query(moa, "play::mechanism@1", "path", lift_path, game);
rc = motech_moa_load(moa, &lift);
rc = motech_moa_attach(moa, "lift", "Lift", entity);
```

3. Call `motech_moa_tick` once in each tick, match the voices of the game to `motech_moa_loops`, send other events with `motech_moa_send` and call `motech_moa_detach` when an entity goes.
4. List the part of `motech_moa_state_part` in `state` of the GameMod.

[motech_moa.h](include/motech_moa.h) holds the whole contract. [test_moa.c](tests/test_moa.c) is a complete GameMod.

## Engine modules

[engine.capabilities.json](engine.capabilities.json) defines them. The plugin refuses a table whose engine part differs from its own.

- `engine::entity`: ways, visibility, players and the events `start`, `tick` and `touch`. The game always gives `scene`.
- `engine::light`: light groups from `scene`, and light cues from `cues`.
- `engine::random`: draws that the seed, the tick, the target and a salt fix, from the shared random record in `scene`.
- `engine::sound`: sound cues from `cues`: `play` once, `play_loop` until `stop`.
- `engine::physics`: place, speed and a push, from `bodies`.
- `engine::input`: actions and axes of the player who controls the target, from `controls`.

Only `scene` is mandatory. A part that the game leaves out is not offered. A script that needs it is refused at load, and the log names the function.

## Rules

- `dt` comes from the exact `MoTechTickRate` of the engine.
- No handler runs inside another. An event that a command sends waits until the handler ended.
- `max_events` limits what the commands of one call may cause, so two scripts that signal each other cannot hang a tick.
- A sound and a light cue leave the tick as a tick event. `on_event` gets each once, also after a rollback.
- A cue of `play_loop` is tick state and no event. `motech_moa_loops` lists it until `stop` or `motech_moa_detach` ends it, and a rollback or a load brings the list of that tick back. `max_loops` limits the list.
- The state part covers every repeating cue and every instance: its fields, whether a fault stopped it and which instances there are. A restore attaches and detaches as needed.
- A save names a module by its bytes, so it loads only with the same build of the scripts.

## Faults

A fault stops its instance, keeps its last good state and goes to the log of the engine:

```text
moa: fault MOA6002 at lift.moa:46 in Lift, event touch, entity 5, tick 20
```

A rollback that runs the tick again logs it again.

## Build

```sh
cmake -S plugins/moa -B build-moa -DMOTECH_SOURCE_DIR=/path/to/motech
cmake --build build-moa
ctest --test-dir build-moa --output-on-failure
```

It needs a C23 compiler and a little endian machine. The build fetches MoA at a pinned commit. Built alone with `FETCHCONTENT_BASE_DIR` in the environment, it takes the source from that folder. To build offline, set `FETCHCONTENT_SOURCE_DIR_MOA` to a local copy.

The `moa` command needs POSIX. On Windows, and in a cross build without an emulator, set `MOTECH_MOA_MODULES` to the folder `modules` of another build. Modules are the same for every system.
