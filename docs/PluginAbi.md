[Up](Home)

# Plugin ABI

The ABI is defined in `include/motech/plugin.h`. A plugin talks to the engine only through this ABI.

## Version

- `MOTECH_ABI_VERSION` packs a major in the high 16 bits and a minor in the low 16 bits.
- A major change MUST break compatibility.
- A minor change MUST only add.
- `motech_abi_compatible(host, plugin)` answers whether a plugin runs on a host.
- The registry MUST refuse a different major version with `MOTECH_ERR_VERSION`.

## Kinds

`MoTechPluginKind` names the plugin kinds.

- Pack
- Renderer
- Ui
- Input
- Audio
- Net
- Physics
- GameMod

Kinds without a defined function table are opaque to the registry.

## Plugin info

`MoTechPluginInfo` holds four fields.

- `kind` is a `MoTechPluginKind` value.
- `abi_version` is the version the plugin was built for.
- `name` is a stable plugin name.
- `api` points to the kind specific function table.

The function table MUST outlive its registration.

## Registry

- The registry holds at most one plugin per kind.
- `motech_plugin_register` returns `MOTECH_ERR_EXISTS` when the kind is taken.
- `motech_plugin_unregister` removes a kind.
- `motech_plugin_find` looks a kind up.
- `motech_plugin_count` counts registered plugins.

## GameMod host table

A GameMod receives a host table with six services.

- `log`
- `cvar`
- `cmd`
- `clock`
- `pack`
- `query_plugin`

## GameMod callbacks

- `init` runs once after boot.
- `tick(fixed_dt)` runs per fixed step.
- `render(alpha)` runs per frame.
- `on_input` receives input events.
- `shutdown` runs once at exit.

A GameMod MUST supply every callback.

The `reload`, `reconfigure` and `reseed` hooks are optional. `reseed` restarts the random sequences of the game from the seed. ABI major 2 added it.

## External plugins

- Concrete backends for Renderer, Audio, Physics, and Net live outside MoTech as separate plugins implementing the subsystem C ABI headers.
- A plugin MAY be absent. A game MUST query `motech_plugin_find` before using an optional plugin.
