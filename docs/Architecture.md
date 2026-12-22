[Up](Home)

# Architecture

Static ISO C23 libraries linking `-lm` only. Public API is `include/motech/`.

## Targets

- Contracts: `status.h`, `vec3.h`, `plugin.h`, `fs.h`.
- Core: `motech_core`, `motech_input`.
- Subsystems: `motech_pack`, `motech_ui`, `motech_render` (links `motech_ui`), `motech_audio`, `motech_physics`, `motech_net`.
- Conformance: `motech_conformance`. Umbrella target: `motech`.

## Boot Contract

- `motech_engine_boot` MUST refuse any missing console command, GameMod callback, or host service with an explicit status.
- With `config_dir` set, boot runs `config.cfg` before `GameMod.init`.

## Console, Config, and Loop

- Mandatory commands: `help`, `cvarlist`, `cmdlist`, `set`, `get`, `toggle`, `echo`, `exec`, `history`, `clear`.
- `writeconfig`, `bind`, `unbind`, `unbindall`, `seta`, and `exec` persist archived cvars and key binds.
- Fixed timestep loop: `tick(fixed_dt)`, `render(alpha)`.
- No restarts: settings, graphics, audio, bindings, and content pack changes MUST apply live without restarting the process.

## Packs and Content Sandboxing

- Mount order: `base/` then ordered `mods/<name>/`. Later layers override earlier ones.
- Validated asset kinds: `images/*.png`, `textures/*.png`, `textures/*.txt`, `fonts/*.png`, `audio/*.wav`, `music/*.mid`, `models/*.glb`, `data/*.json`, text, binary.
- Content isolation: user and mod packs are data-only and read-only through `MoTechPackApi`. Native binaries, path traversal, and host filesystem escapes are forbidden.
