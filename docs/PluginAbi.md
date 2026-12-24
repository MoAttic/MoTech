[Up](Home)

# Plugin ABI

The ABI is defined in `include/motech/plugin.h`. A plugin talks to the engine only through this ABI.

## Version

- `MOTECH_ABI_VERSION` packs a major in the high 16 bits and a minor in the low 16 bits. The current version is 3.0.
- A major change MUST break compatibility.
- A minor change MUST only add.
- `motech_abi_compatible(host, plugin)` answers whether a plugin runs on a host.

## Table prefix

Every table and config record that can grow starts with `MoTechTableHeader table`.

- `struct_size` is the size of the whole table at the build of its owner.
- `abi_version` is the ABI version it was built for.
- Fill it with `MOTECH_TABLE_HEADER(Type)`. There is no default. A zeroed prefix is refused.
- A reader calls `motech_table_check` before any other member, with `MOTECH_TABLE_BYTES_THROUGH(Type, last 3.0 member)`, never `sizeof`.
- A wrong major returns `MOTECH_ERR_VERSION`, a short table `MOTECH_ERR_CONTRACT`.
- A reader never touches a member at or past `struct_size`. `MOTECH_TABLE_HAS` asks for a member of a later minor.

## Tick rate

A simulation rate is `MoTechTickRate`: `ticks` fixed steps in every `period_ns` nanoseconds. Both are integers, so 60000 ticks in 1001 seconds carries no rounding. A valid rate is from 1 to 1000 ticks per second.

The engine takes the rate in `MoTechEngineConfig.tick_rate`, changes it with `motech_engine_set_tick_rate` and mirrors it into the cvar `engine.tick_rate` as `ticks/period_ns`.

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

A GameMod receives a host table with `log`, `cvar_register`, `cvar_set`, `cmd_register`, `cmd_exec`, `clock`, the pack services, `query_plugin` and `tick_rate`.

## GameMod callbacks

`MoTechGameModApi` starts with the prefix.

- `init` runs once after boot.
- `tick(fixed_dt)` runs per fixed step.
- `render(alpha)` runs per frame.
- `on_input` receives input events.
- `shutdown` runs once at exit.
- `reseed(seed)` restarts every random sequence of the game from a nonzero seed. It runs at boot after `init` and before the first tick, when `g_rngSeed` changes and on each reset.

A GameMod MUST supply each of those six. Boot refuses a missing one with `MOTECH_ERR_CONTRACT`. Only `reload` and `reconfigure(rate)` are optional.

## External plugins

- Concrete backends implement the C ABI headers of their subsystem and stay outside the engine build.
- The default plugins live in `plugins/<name>`: `jolt` for Physics, `ozz` for Animation and `netudp` for Net. Each builds alone with `MOTECH_SOURCE_DIR` as its only input and includes only public headers, so the folder can move to a repository of its own. The guard enforces it, see [Guardrails](Guardrails).
- `motech_conformance_physics`, `motech_conformance_animation`, `motech_conformance_net` and `motech_conformance_net_link` check any backend of those kinds.
- A plugin MAY be absent. A game MUST query `motech_plugin_find` before using an optional plugin.
- A Net backend outside the process MUST encrypt. See [Netplay](Netplay).
