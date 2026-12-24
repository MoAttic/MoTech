[Up](Home)

# GameMod Conformance

A GameMod proves compliance from its own CTest suite. The header is `include/motech/conformance.h`. The library is `motech_conformance`.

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
- `motech_conformance_shared_random` needs no engine. It checks every known answer vector, with floats compared by bit pattern. It also checks keyed draws in any order, refused arguments and a 600 step rollback of the shared record.
- `motech_conformance_rng` runs that check on a booted engine, then checks the seed. That covers boot entropy at 0, refused seeds, a reset that reaches `reseed` and a refused GameMod without the hook. See [ParityAndPhases](ParityAndPhases).
- `motech_conformance_pack` checks pack layering and canonical assets.
- `motech_conformance_input` checks action and axis mapping.
- `motech_conformance_ui` checks 9 slice, anchors and safe zone math.
- `motech_conformance_physics` checks a Physics plugin table. With a saved state it rolls back across a death.
- `motech_conformance_animation` checks an Animation plugin table.
- `motech_conformance_gpu` checks a GPU device table and compares its picture with the software device. `motech_conformance_gpu_size` captures the corners and the center of an output of any size and `motech_conformance_gpu_rate` runs one second of lists and shows at two rates.
- `motech_conformance_net` checks a Network plugin table and `motech_conformance_net_link` checks a backend on two endpoints.
- `motech_conformance_tick_rate`, `participant`, `rollback`, `session` and `netplay` check the netplay layers. `motech_conformance_sim` checks the callbacks of a title. See [Netplay](Netplay).
- `motech_conformance_render` checks a Renderer plugin table.
- `motech_conformance_timing` advances the engine at render cadences derived from its own fixed rate. A golden ratio spreads them around it, so any fixed rate works, 37 Hz and 984 Hz included. The fixed step progression and the alpha stay valid at each of them.
- `motech_conformance_viewport` checks aspect, fit, normalized layout and safe insets on generated surfaces. They run from the largest supported one (20000 by 10984) and its portrait turn to arbitrary mixed sizes. Every result is judged relative to its own magnitude.

## Requirements

- `motech_conformance` needs every module built.
- The physics and render checks take the plugin function table the GameMod uses.
- The pack check takes a `MoTechFs` and a scratch directory.

## Rules

- A GameMod MUST run the full conformance suite in CI.
- A GameMod MUST NOT skip a failing check.
- A GameMod MUST NOT patch the engine to pass a check.
- A conformance check MUST be deterministic and finish in 100 ms.

## Reference

- `tests/fake_game.h` is the reference fake GameMod and `tests/test_e2e_conformance.c` runs the full suite on it.
- `tests/ref_physics.c` is the deterministic reference Physics plugin and `tests/ref_animation.c` the reference Animation plugin.
- `tests/gpu_gl_check.c` runs the GPU checks on the GL driver of the machine.
- `motech_net_loopback_api` gives the deterministic in process Network plugin.
