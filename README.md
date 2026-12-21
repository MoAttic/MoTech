# MoTech

MoTech is a small, modular C11 engine library in the spirit of Quake 3.
The engine knows nothing about any game. Every game, and every community
mod, is a plugin that talks to the engine through a versioned C ABI.

## Modules

Each module is a static library. The core is always built, the rest are
opt in through CMake options.

- motech_core: plugin registry, host services, cvars, console, fixed
  timestep loop with an interpolation alpha.
- motech_pack: layered virtual file system and canonical asset checks.
- motech_ui: 9 slice splitting, HUD anchors, safe zone, transition math.
- motech_input: native action and axis mapping with rebinding.
- motech_physics: physics and ragdoll plugin contract helpers.
- motech: umbrella target that links every enabled module.

## Plugins

A plugin has a kind (Pack, Renderer, Ui, Input, Audio, Net, Physics,
GameMod) and an ABI version. The registry accepts one plugin per kind and
refuses a different major version. A GameMod receives a host table with
log, cvar, cmd, clock, pack and query_plugin services, then gets init,
tick(fixed_dt), render(alpha), on_input and shutdown calls.

## Packs

A game is the directory base/ plus ordered directories mods/NAME/. Later
mods override earlier ones, so resolution is deterministic. Files are plain
and editable: images/*.png, audio/*.wav, music/*.mid and data/*.json.

## Build

    cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
    cmake --build build
    ctest --test-dir build --output-on-failure

Options: MOTECH_BUILD_PACK, MOTECH_BUILD_UI, MOTECH_BUILD_INPUT,
MOTECH_BUILD_PHYSICS and MOTECH_BUILD_TESTS, all on by default.

## Layout

- include/motech/ public headers, the only supported API.
- src/ one folder per module.
- tests/ unit tests per module and an end to end fake game mod test,
  including a deterministic reference physics plugin.

## License

MIT.
