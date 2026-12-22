[Up](Home)

# Architecture

MoTech is a 4-tier shape forcing micro game engine library in pure ISO C23 linking only `-lm`. Public headers in `include/motech/` are the only supported API. See [TiersAndGuardrails](TiersAndGuardrails) for enforced dependency boundaries.

## Modules by Tier

- **Tier 0 (Contracts):** `status.h`, `vec3.h`, `plugin.h`, `fs.h` (ISO C23 stdlib only).
- **Tier 1 (Core Runtime):** `motech_core` (registry, host services, cvars, console, config, fixed timestep loop) and `motech_input` (action/axis bindings).
- **Tier 2 (Subsystem Shapes):** `motech_pack` (layered VFS and asset checks), `motech_ui` (9 slice, HUD anchors, safe zone, transitions), `motech_render` (Renderer ABI, PBR scene submission, headless software reference; depends on `motech_ui`), `motech_audio` (Audio ABI, deterministic stereo PCM mixer, WAV loader), `motech_physics` (rigid body, raycast, and ragdoll ABI contract), `motech_net` (session, peer, channel, and packet ABI contract).
- **Tier 3 (Conformance and External Plugins):** `motech_conformance` (reusable E2E checks). Concrete GPU, audio, physics, and network backend plugins live outside MoTech and implement Tier 2 C ABI headers.
- `motech` is an umbrella target that links every enabled module.

## Boot Refusal Contract

- `motech_engine_boot` starts the engine and the GameMod.
- Boot MUST refuse a missing console command, a missing GameMod callback, or an unwired host service with an explicit status and message.
- With `config_dir` set, boot runs `config.cfg` before the GameMod starts.

## Console, Config, and Loop

- The console ships ten mandatory commands: `help`, `cvarlist`, `cmdlist`, `set`, `get`, `toggle`, `echo`, `exec`, `history`, and `clear`.
- `writeconfig` persists archived cvars and key binds to `config.cfg`; `bind`, `unbind`, and `exec` follow Quake 3 semantics.
- The loop runs a fixed timestep: `tick` receives `fixed_dt`, `render` receives interpolation `alpha`.

## Packs

- A game mounts `base/` followed by ordered `mods/<name>/` directories. Later mods override earlier ones deterministically.
- Canonical editable assets live under `images/*.png`, `audio/*.wav`, `music/*.mid`, `models/*.glb`, and `data/*.json`.
