# Architecture

MoTech is a set of static libraries. Public headers in `include/motech/` are the only supported API.

## Modules

- `motech_core` holds the plugin registry, host services, cvars, console and the fixed timestep loop. It is always built.
- `motech_pack` holds the layered virtual file system and canonical asset checks.
- `motech_ui` holds 9 slice splitting, HUD anchors, safe zone and transition math.
- `motech_input` holds native action and axis mapping with rebinding.
- `motech_physics` holds the physics and ragdoll plugin contract helpers.
- `motech_render` holds the Renderer plugin ABI and a headless software renderer. It needs `motech_ui`.
- `motech_audio` holds the Audio plugin ABI, a deterministic stereo PCM mixer and a WAV loader.
- `motech_conformance` holds reusable E2E checks. It needs every module above.
- `motech` is an umbrella target that links every enabled module.

## Build options

- `MOTECH_BUILD_PACK`, `MOTECH_BUILD_UI`, `MOTECH_BUILD_INPUT`, `MOTECH_BUILD_PHYSICS`, `MOTECH_BUILD_RENDER`, `MOTECH_BUILD_AUDIO` and `MOTECH_BUILD_TESTS` default to ON.
- `MOTECH_BUILD_JOLT` defaults to OFF. It builds the optional Jolt physics plugin and needs `MOTECH_BUILD_PHYSICS`.
- `MOTECH_SANITIZE` builds with ASan, UBSan and LSan.

## Boot

- `motech_engine_boot` starts the engine and the GameMod.
- Boot MUST refuse a missing console command.
- Boot MUST refuse a missing GameMod callback.
- Boot MUST refuse an unwired host service.
- Each refusal returns a status and a message.
- With `config_dir` set, boot runs `config.cfg` before the GameMod starts.

## Console and config

- The console ships ten commands: `help`, `cvarlist`, `cmdlist`, `set`, `get`, `toggle`, `echo`, `exec`, `history` and `clear`.
- The console opens and closes on a key and captures input while open.
- `writeconfig` saves every archived cvar and every bind to `config.cfg`.
- `bind` and `unbind` map keys to console commands.
- `exec` loads a config back.

## Loop

- The loop runs a fixed timestep.
- The GameMod `tick` receives `fixed_dt`.
- The GameMod `render` receives an interpolation alpha.

## Packs

- A game is the directory `base/` plus ordered directories `mods/NAME/`.
- Later mods override earlier ones. Resolution is deterministic.
- Files are plain and editable: `images/*.png`, `audio/*.wav`, `music/*.mid` and `data/*.json`.

## Layout

- `include/motech/` holds the public headers.
- `src/` holds one folder per module.
- `plugins/jolt/` holds the Jolt physics plugin.
- `tests/` holds unit tests per module and an end to end fake GameMod test.
