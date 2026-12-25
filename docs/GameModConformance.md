[Up](Home)

# GameMod Conformance

A GameMod proves compliance from its own CTest suite with `include/motech/conformance.h` and the library `motech_conformance`.

## Use

1. The test links `motech_conformance`.
2. The test boots its engine.
3. The test calls `motech_conformance_run_all`.
4. The test fails when the report holds a failure.

`motech_conformance_init` sets up a report with a log callback.

## Checks

Each check records passes and failures in the report.

- `motech_conformance_console` checks the ten console commands.
- `motech_conformance_engine` checks boot and the GameMod callbacks, `reseed` included.
- `motech_conformance_determinism` runs ticks of the booted engine twice from one saved state. A render and a pause must change nothing. The full proof is below.
- `motech_conformance_shared_random` needs no engine. It checks every known answer vector, with floats compared by bit pattern. It also checks keyed draws in any order, refused arguments and a 600 step rollback of the shared record.
- `motech_conformance_rng` runs that check on a booted engine, then checks the seed. That covers boot entropy at 0, refused seeds, a reset that reaches `reseed` and a refused GameMod without the hook. See [ParityAndPhases](ParityAndPhases).
- `motech_conformance_pack` checks pack layering and canonical assets.
- `motech_conformance_input` checks action and axis mapping.
- `motech_conformance_ui` checks 9 slice, anchors and safe zone math.
- `motech_conformance_physics` checks a Physics plugin table. With a saved state it rolls back across a death and a changed mass.
- `motech_conformance_animation` checks an Animation plugin table.
- `motech_conformance_audio` checks an Audio plugin table and, when given the cvars, the volume cvars.
- `motech_conformance_config` checks that binds and archived cvars save and load.
- `motech_conformance_gpu` checks a GPU device table and compares its picture with the software device. `motech_conformance_gpu_size` captures the corners and the center of an output of any size and `motech_conformance_gpu_rate` runs one second of lists and shows at two rates.
- `motech_conformance_net` checks a Network plugin table and `motech_conformance_net_link` checks a backend on two endpoints.
- `motech_conformance_tick_rate`, `participant`, `rollback`, `session` and `netplay` check the netplay layers. `motech_conformance_sim` checks the callbacks of a title. See [Netplay](Netplay).
- `motech_conformance_controllers` checks that a title cannot tell its controllers apart. The proof is below.
- `motech_conformance_render` checks a Renderer plugin table.
- `motech_conformance_scene` checks a Scene plugin table. It runs `motech_conformance_lighting`, which draws all combinations of the `baked`, `dynamic`, `shadows`, `bump` and `effect` toggles twice. Each color channel follows only its own toggles (baked, dynamic with shadows and bump, effect with bump), and a bad toggle bit or bake must be refused. `motech_conformance_lighting_size` checks the toggles at one frame size.
- `motech_conformance_timing` advances the engine at render cadences derived from its own fixed rate. A golden ratio spreads them around it, so any fixed rate works, 37 Hz and 984 Hz included. The fixed step progression and the alpha stay valid at each of them.
- `motech_conformance_viewport` checks aspect, fit, normalized layout and safe insets on generated surfaces. They run from the largest supported one (20000 by 10984) and its portrait turn to arbitrary mixed sizes. Results are judged relative to their magnitude.

## Determinism proof

`motech_conformance_proof` in `motech/conformance_proof.h` is a test of its own. The game gives it a callback that creates its engine, one that destroys it and one that scripts the inputs of a tick. The proof pins the seed, boots and compares the hash of every part after every tick in six passes.

1. The first run records the hashes.
2. A second run on a fresh engine gives them again.
3. Every few ticks a wrong guess runs, the state goes back and the true ticks run twice.
4. A fresh engine takes the state from the middle of the first run and plays on.
5. A run on many physics threads gives the hashes of one thread.
6. The rollbacks give them on many threads too.

A failure names the pass, the first tick and the part that differ. `MoTechProofResult` holds them and the last hash. Compare that hash between Linux, Windows and Arm.

`tests/determinism_proof.c` runs `MOTECH_PROOF_TICKS_USUAL` ticks on the reference plugins. `motech_conformance_reference_proof` runs a built in GameMod over any Physics or Animation plugin, and the default plugins use it in their own tests.

## Controller proof

`motech_conformance_controllers` enforces the Second Rule of [Architecture](Architecture). The title gives its `MoTechSimOps`, bot, participant mask and length. Every pass starts from one saved state.

1. The bot plays alone. The check keeps each tick's state hash and records a demo.
2. `LOCAL_HUMAN` controllers sample the same commands.
3. `REMOTE_NET` controllers receive them from real sessions over a lossy, delayed loopback link.
4. `REPLAY_DEMO` controllers read them from the recorded bytes.
5. All four kinds share the participants and each hands over to another kind halfway.

Each pass MUST give the commands and hashes of the first pass. A failure names the pass, tick and part that differ. A bot that writes the world past its command fails, as does a step that treats one kind another way. `motech_conformance_run_all` runs the proof on the toy world.

## Additive mods

Additive mods are a core contract. The calls are in `motech/catalog.h`.

- A GameMod MUST declare `MOTECH_MOD_ADDITIVE` to take new rosters, arenas, modes and assets from mods.
- A GameMod MUST build its roster, arena, mode and asset entries with `motech_catalog_merge`. It lists base first, then each addition in load order.
- An entry is named by its kind and id. An added id that is already taken refuses the merge with `MOTECH_ERR_EXISTS`.
- An override needs both `MOTECH_MOD_OVERRIDE` on the game and `MOTECH_ENTRY_OVERRIDE` on the mod entry. It keeps the place of its target. An override of no entry is refused.
- A refused merge changes no output and names the layer and entry. The GameMod MUST report it, and MAY merge again without that mod.
- Pack files: with `MOTECH_MOD_ADDITIVE` alone, the boot gate masks a mod that holds a file of base or of an earlier mod, or a file outside the open folders.
- Without `MOTECH_MOD_ADDITIVE`, the boot gate masks a mod that holds a file which neither base nor the boot catalog lists.
- A mounted mod that holds a non canonical path, or that cannot be listed, is masked whole. The other mods stay.
- `MOTECH_MOD_ASSETS_OVERRIDE` is the separate opt in for replacing pack files. With it, a later layer replaces an earlier file. The open folder check still covers every file of a mod, files no catalog lists included.

## Requirements

- `motech_conformance` needs every module built.
- The physics and render checks take the plugin function table the GameMod uses.
- The pack check takes a `MoTechFs` and a scratch directory.

## Rules

- A GameMod MUST run the full conformance suite and the determinism proof in CI on every platform it ships on.
- A GameMod with participants MUST run `motech_conformance_controllers` on its own simulation and its own bot.
- A GameMod MUST NOT skip a failing check.
- A GameMod MUST NOT patch the engine to pass a check.
- A conformance check MUST be deterministic and finish in 100 ms. The determinism proof is no unit test and has a bound of its own.

## Reference

- `tests/fake_game.h` is the reference fake GameMod and `tests/test_e2e_conformance.c` runs the full suite on it.
- `tests/test_conformance_controllers.c` runs the controller proof with a scripted bot, a bot that reads the world, a cheating bot and an unfair simulation.
- `tests/ref_physics.c` is the deterministic reference Physics plugin and `tests/ref_animation.c` the reference Animation plugin.
- `tests/gpu_gl_check.c` runs the GPU checks on the GL driver of the machine.
- `motech_net_loopback_api` gives the deterministic in process Network plugin.
