# MoTech

MoTech is a small, modular ISO C23 engine library in the spirit of Quake 3.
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
- motech_render: Renderer plugin ABI and a headless software renderer
  for quads, 9 slice panels and flat triangles into an RGBA8 buffer.
- motech_audio: Audio plugin ABI, a deterministic stereo PCM mixer with
  the s_volume and s_musicvolume cvars, and a WAV loader.
- motech_conformance: reusable E2E conformance checks, see below.
- motech: umbrella target that links every enabled module.

## Contract

The console is demanded. It ships ten built in commands: help, cvarlist,
cmdlist, set, get, toggle, echo, exec, history and clear. It opens and
closes on a key, captures input while open and keeps a log and history.
motech_engine_boot refuses a missing console command, a missing GameMod
callback (init, shutdown, tick, render, on_input) or an unwired host
service, with a clear status and message.

Config persistence follows Quake 3. writeconfig saves every archived
cvar and every bind to config.cfg, bind and unbind map keys to console
commands, and exec loads a config back. With config_dir set, boot runs
config.cfg before the GameMod starts.

A GameMod proves compliance from its own CTest suite by booting its
engine and calling motech_conformance_run_all (motech/conformance.h).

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
MOTECH_BUILD_PHYSICS, MOTECH_BUILD_RENDER, MOTECH_BUILD_AUDIO and
MOTECH_BUILD_TESTS, all on by default.

## Layout

- include/motech/ public headers, the only supported API.
- src/ one folder per module.
- tests/ unit tests per module and an end to end fake game mod test,
  including a deterministic reference physics plugin.

## Documentation

Guides live in [docs](docs/Home.md).

## License

MIT.
