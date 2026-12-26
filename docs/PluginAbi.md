[Up](Home)

# Plugin ABI

The ABI is defined in `include/motech/plugin.h`. A plugin talks to the engine only through this ABI.

## Version

- `MOTECH_ABI_VERSION` packs a major in the high 16 bits and a minor in the low 16 bits. The current version is 7.0.
- A major change MUST break compatibility.
- A minor change MUST only add.
- `motech_abi_compatible(host, plugin)` answers whether a plugin runs on a host.

## From 6.0 to 7.0

A light is shadowed by default. `MOTECH_LIGHT_CAST_SHADOW` is gone and bit 0 of the light flags is now `MOTECH_LIGHT_NO_SHADOW`, its opposite.

- A light with zero flags casts shadows, self shadows included.
- Set `MOTECH_LIGHT_NO_SHADOW` on a light that must pass everything.
- A plugin or a table built for 6.0 returns `MOTECH_ERR_VERSION`.

A game moves its engine pin, removes the old flag, marks its unshadowed lights and builds the engine, the game and every plugin together.

## From 5.0 to 6.0

`MoTechGpuOverlayRun` gained `blend`, `repeat`, `vertices` and `indices` with their counts. A show holds the runs in an array, so each run after the first moved and this is no minor change. No member changed its name or its meaning.

- A zeroed new member keeps what 5.0 drew: source over, clamped texture places and no triangles.
- `quads` may be nullptr when `quad_count` is 0.
- `blend` stands right after `linear`, so a list by position no longer compiles. Write the members of a run by name.

A game moves its engine pin and builds the engine, the game and every plugin together.

## From 4.0 to 5.0

The participant contract lost its shooter terms. A rename removes a public name, so it is no minor change. No old name remains.

- `MOTECH_MOVE_SHOT` is `MOTECH_MOVE_TIMED`.
- `MoTechMoveCmd.shot_fraction` is `action_fraction`.
- `motech_shot_view_time` is `motech_action_view_time`.
- `motech_session_shot_view` is `motech_session_action_view`.
- New: `motech_conformance_controllers` with `MoTechConformanceControllers`.
- The scene light flag for effect lights is `MOTECH_LIGHT_EFFECT` and its lighting toggle is `MOTECH_LIGHTING_EFFECT`.

No struct size, member offset, enum value or function table changed, and a move command keeps its 32 bytes. A demo recorded as raw commands still reads. The version number alone refuses the rest:

- A plugin or a table built for 4.0 returns `MOTECH_ERR_VERSION`.
- A 4.0 peer cannot join a 5.0 host, nor the other way round.
- A state that the `jolt` plugin saved under 4.0 is refused.

A game moves its engine pin, replaces the renamed names where it uses them and builds the engine, the game and every plugin together. A game that never used them only rebuilds. A game with participants also adds the [controller proof](GameModConformance) to its tests.

## Table prefix

Every table and config record that can grow starts with `MoTechTableHeader table`.

- `struct_size` is the size of the whole table at the build of its owner.
- `abi_version` is the ABI version it was built for.
- Fill it with `MOTECH_TABLE_HEADER(Type)`. There is no default. A zeroed prefix is refused.
- A reader calls `motech_table_check` before any other member, with `MOTECH_TABLE_BYTES_THROUGH(Type, last 7.0 member)`, never `sizeof`.
- A wrong major returns `MOTECH_ERR_VERSION`, a short table `MOTECH_ERR_CONTRACT`.
- A reader never touches a member at or past `struct_size`. `MOTECH_TABLE_HAS` asks for a member of a later minor.

## Tick rate

A simulation rate is `MoTechTickRate`: `ticks` fixed steps in every `period_ns` nanoseconds. Both are integers, so 60000 ticks in 1001 seconds carries no rounding. A valid rate is from 1 to 1000 ticks per second.

The engine takes the rate in `MoTechEngineConfig.tick_rate`, changes it with `motech_engine_set_tick_rate` at the top of the next tick and mirrors it into the cvar `engine.tick_rate` as `ticks/period_ns`.

## Kinds

`MoTechPluginKind` names the plugin kinds: Pack, Renderer, Ui, Input, Audio, Net, Physics, Animation, GameMod and Gpu. Kinds without a defined function table are opaque to the registry.

## Plugin info

`MoTechPluginInfo` holds the prefix and four fields.

- `kind` is a `MoTechPluginKind` value.
- `api_size` is the size of the function table at the build of the plugin and is never 0.
- `name` is a stable plugin name.
- `api` points to the kind specific function table. It MUST outlive its registration.

## Registry

- The registry holds at most one plugin per kind.
- `motech_plugin_register` returns `MOTECH_ERR_EXISTS` when the kind is taken and `MOTECH_ERR_INVALID` on an `api_size` of 0.
- `motech_plugin_unregister` removes a kind, `motech_plugin_find` looks one up and `motech_plugin_count` counts them.

## GameMod host table

A GameMod receives a host table with `log`, `cvar_register`, `cvar_set`, `cmd_register`, `cmd_exec`, `clock`, the pack services, `query_plugin`, `tick_rate`, `cmd_register_simulation`, `tick` and `emit`.

- A command that changes the simulation MUST be registered with `cmd_register_simulation`. A cvar that a tick reads MUST carry `MOTECH_CVAR_SIMULATION`. Both then enter as tick inputs.
- `clock` serves the picture only. A tick that calls it fails.
- `emit` sends a tick event out of a tick. The tick, the kind, the entity and the serial name it.

## GameMod callbacks

`MoTechGameModApi` starts with the prefix.

- `init` runs once after boot.
- `tick(fixed_dt)` runs per fixed step.
- `render(alpha)` runs per frame.
- `on_input` receives input events at the top of a tick.
- `shutdown` runs once at exit.
- `reseed(seed)` restarts every random sequence of the game from a nonzero seed. It runs at boot after `init` and before the first tick, when `g_rngSeed` changes and on each reset.

- `state(out)` lists the parts of the tick state. `motech_shared_random_state_part`, `motech_input_state_part`, `motech_animation_state_part` and `motech_physics_state_part` make the usual ones.
- `on_event(event)` gets each new tick event once, after its tick, to play a sound or show a prompt.

A GameMod MUST supply each of those eight. Boot refuses a missing one with `MOTECH_ERR_CONTRACT`. Only `reload`, `reconfigure(rate)` and `on_view_input(event)` are optional. The last one gets every event at once, also while paused, for menus and the own view angle.

## Spatial sound hooks

`motech/audio_spatial.h` is the one spatializer. It is no kind of the registry. A game passes `MoTechSpatialHooks` to it, a table with the prefix, and each callback is optional. It is new in 6.0 and changes no older table.

- `motech_spatial_place` turns listeners and an emitter into gain, pan and direction. `occlude` answers what stands between them.
- `motech_spatial_voice_render` adds a voice to a stereo bus. `hrtf` replaces the split by left and right.
- `motech_spatial_output_apply` ends the chain: a crossfeed for headphones or a spread for 5.1 and 7.1. A game MUST NOT keep one of its own.
- No call assumes a sample rate. Times are seconds and hertz.

## External plugins

- Concrete backends implement the C ABI headers of their subsystem and stay outside the engine build.
- The default plugins live in `plugins/<name>`: `jolt` for Physics, `ozz` for Animation, `netudp` for Net and `profiler` for the profiler seam. Each builds alone with `MOTECH_SOURCE_DIR` as its only input and includes only public headers, so the folder can move to a repository of its own. The guard enforces it, see [Guardrails](Guardrails).
- `plugins/oled_care` is an optional filter that wraps a GPU device table. See `plugins/oled_care/README.md` and [oled_care.h](include/motech/oled_care.md).
- `motech_conformance_physics`, `motech_conformance_animation`, `motech_conformance_net` and `motech_conformance_net_link` check any backend of those kinds.
- The profiler seam `motech/profiler.h` is no kind of the registry, since it times work of any thread before and after an engine lives. `motech_profile_bind` takes its table. The seam is empty unless the build sets `MOTECH_PROFILE`, which a Release or MinSizeRel build refuses.
- A plugin MAY be absent. A game MUST query `motech_plugin_find` before using an optional plugin.
- A Net backend outside the process MUST encrypt. See [Netplay](Netplay).
