[Up](Home)

# Architecture

Static ISO C23 libraries linking `-lm` only. Public API is `include/motech/`.

## First Rule: Deterministic Everything

One tick is a pure step from the prior state, the tick inputs and the seed to the next state. No clock, thread order, pointer value or file order MAY reach the simulation.

- State: everything a tick reads or writes belongs to a named part of one state set. The functions of `motech/state.h` save, restore and hash that set for the engine, the GameMod, rewind, savestate and the rollback ring.
- Inputs: keys, simulation commands and `MOTECH_CVAR_SIMULATION` cvars enter at the top of a tick and nowhere else. `motech_engine_set_recorder` sees them all for replay.
- Seed: the boot seed is drawn once from outside, with no pointer value in it. Boot logs it, the cvar `engine.boot_seed` shows it and the saved state holds it.
- Pause: `motech/pause.h` decides what a pause stops. `motech_engine_set_paused` stops every tick of the whole engine and takes `sim_frozen`. `motech_engine_step` runs one tick and stops.
- Picture: `render` blends two ticks and never changes state. Only the picture reads the clock. A tick that reads the host clock fails with `MOTECH_ERR_CONTRACT`.
- Sound and prompts: they follow the state through tick events and never live in it. The engine delivers an event once, so a rollback never plays a sound twice.
- Proof: every GameMod MUST pass `motech_conformance_proof`. See [GameModConformance](GameModConformance).

| Part of the engine | State | Tick input | Follows the state |
| --- | --- | --- | --- |
| Engine | tick count, boot seed, simulation cvars | | pause, step, alpha |
| Audio | | | voices, started by tick events |
| Animation | clip cursors and the sampled pose | | poses for the picture |
| Physics | bodies, ragdolls, joints, drives, mask, matter | | |
| Input, look, cursor, touch, seat | the input map of a tick | every event | menus, own view angle, prompts |
| Console and cvars | simulation cvars | simulation commands and cvars | every other command and cvar |
| Rollback | the same state set | the move commands | corrections that fade |

Level meshes, clips and skeletons are content, never changed after creation and never saved.

## Second Rule: One Controller Contract

Every participant is driven by one stream of commands, one per tick. A local human, a remote peer, a bot and a recorded demo fill the same `MoTechMoveCmd`. The simulation MUST NOT know or ask which one it was.

- One way in: a controller changes the world through its command and nothing else. A bot MAY read the world and MUST NOT write it.
- No branch: `MoTechSimInput` names no controller, so a match needs no special path for multiplayer, bots or demos.
- Handover: any kind takes over from any other at a tick boundary, as when a bot replaces a friend who dropped.
- Self play: an attract demo or bot match drives AI, physics, camera, controls, picture, sound and rollback without hands, and replays bit for bit.
- Any genre: the command holds buttons, axes, view angles and title bytes. The title gives them meaning, and the engine names no genre.
- Proof: every title with participants MUST pass `motech_conformance_controllers`. See [GameModConformance](GameModConformance).

## Targets

- Contracts: `status.h`, `vec3.h`, `plugin.h`, `state.h`, `step.h`, `frame_ring.h`, `profiler.h`, `fs.h`, `text.h`. `motech_contracts` holds the plugin ABI, the tick rate, the tick state, the fixed step clock, the frame timing ring and, with `MOTECH_PROFILE`, the profiler seam. `motech_core` builds the code behind `fs.h`.
- Core: `motech_core` (links `motech_contracts` and `motech_rng`), `motech_input`.
- Deterministic random: `motech_rng` (`rng.h`, `shared_random.h`).
- Subsystems: `motech_pack`, `motech_ui`, `motech_render` (links `motech_ui`), `motech_audio`, `motech_physics`, `motech_animation`, `motech_net`.
- GPU: `motech_gpu` holds the device contract with a software and an OpenGL backend. It includes no GL header and links no GL library.
- Navigation: `motech_nav` finds paths.
- Netplay: `motech_participant`, `motech_sim`, `motech_rollback`, `motech_session`. See [Netplay](Netplay).
- Screen and input leaves: `motech_interp`, `motech_viewport`, `motech_look`, `motech_mouse_to_stick`, `motech_pointer`, `motech_cursor`, `motech_touch`, `motech_seat`, `motech_prompt`.
- Pause and threads: `motech_pause` holds the pause contract. `motech_mailbox` shares one small value between threads without a lock.
- Conformance: `motech_conformance`. Umbrella target: `motech`.

## Boot Contract

- `motech_engine_boot` MUST refuse any missing console command, GameMod callback, or host service with an explicit status.
- With `config_dir` set, boot runs `config.cfg` before `GameMod.init`.

## Console, Config, and Loop

- Mandatory commands: `help`, `cvarlist`, `cmdlist`, `set`, `get`, `toggle`, `echo`, `exec`, `history`, `clear`.
- The engine adds `pause`, `step` and `rng_reset`.
- `writeconfig`, `bind`, `unbind`, `unbindall`, `seta`, and `exec` persist archived cvars and key binds.
- Fixed timestep loop: `tick(fixed_dt)`, `render(alpha)`. Every due tick runs before the picture. The loop keeps its time in a `MoTechStepClock`, as a tool without an engine does.
- Frame timing: `motech_engine_set_frame_ring` records each frame in a ring of the caller. A frame longer than its threshold reaches the spike hook.
- Order inside a tick: the tick inputs in the order they arrived, game logic and animation, one physics step, reading the bodies back, then the save for rollback. A push of this tick then moves the body in this tick.
- The picture blends the last two ticks with `motech_interp_pose`, so its rate has no limit and never changes a match. The world is drawn one tick late, and the own view angle is not. A body that appears or teleports is not blended.
- No restarts: settings, graphics, audio, bindings, and content pack changes MUST apply live.

## Packs and Content Sandboxing

- Mount order: `base/`, then `mods/<name>/` in load order.
- Additive mods: `MOTECH_MOD_ADDITIVE` lets mods extend base with new files and catalog entries. A collision is refused: the boot gate masks the mod and `motech_catalog_merge` refuses the merge. See [GameModConformance](GameModConformance).
- Overrides are explicit opt in. A catalog entry needs `MOTECH_MOD_OVERRIDE` on the game and `MOTECH_ENTRY_OVERRIDE` on the mod entry. Replacing a pack file needs `MOTECH_MOD_ASSETS_OVERRIDE`, and a file the boot catalog lists also needs `allow_mod_override`. The boot gate holds every file of a mod to the open folders, unlisted files under `MOTECH_MOD_ASSETS_OVERRIDE` included.
- The boot gate mounts no mod for a game that declares neither `MOTECH_MOD_ADDITIVE` nor `MOTECH_MOD_ASSETS_OVERRIDE`. A mod name is 1 to 64 bytes of `a` to `z`, `0` to `9`, `_` and `-`. Any other name refuses the gate.
- Asset kinds by folder: `images/` and `textures/` `.png` `.txt`, `fonts/` `.png`, `audio/` `.wav` `.mid`, `music/` `.mid`, `models/` `.glb`, `data/` `.json` `.txt` `.cfg` `.bin`, `levels/` `.json` `.glb` `.bin`.
- Boot asset catalog: a game declares a `MoTechModpackDecl` with its capabilities, its allowed folders and one `MoTechEditionCatalog` per recognized ROM edition. Each catalog lists the exact files, formats and geometry rules. See [catalog](src/pack/catalog.md).
- Integrity gate: `MoTechBootGate` detects the edition from the pack manifest and checks as many catalog files per step as the caller asks. A host worker or a headless test drives the scan. An unknown edition is fatal. A bad base file blocks Continue when its catalog entry sets `fatal_if_missing`. A bad mod is never fatal: a bad file, a non canonical path or a folder that cannot be listed masks that whole mod back to base on Continue. Re-extract runs the game callback and scans again without a restart.
- HD overrides: a `MoTechAssetRule` states a design size in logical units. An image passes when it keeps the aspect ratio, is at least `min_scale` times the design size and fits in `max_dim`, if set. A font grid also divides evenly into its columns and rows. The game declares `MOTECH_MOD_HD_TEXTURES` or `MOTECH_MOD_HD_FONTS` to accept oversized overrides.
- Content isolation: user and mod packs are data-only and read-only through `MoTechPackApi`. Native binaries, path traversal, and host filesystem escapes are forbidden.
