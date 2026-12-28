[Up](Home.md)

# Parity And Phases

A native build refactored on MoTech MUST behave like the build it replaces. This page describes how that is proven and in which order. It applies to any original console baseline, such as N64 or PS2. The capture rules in full are in [ParityCapture](ParityCapture).

## Deterministic seeding

The same scenario MUST play the same way on every run. Without that, a difference between two builds cannot be told apart from chance.

- The cvar `g_rngSeed` is an unsigned 64 bit decimal number. Any other text is refused.
- At 0, the default, the run uses a seed drawn once from boot entropy. Boot logs it as `rng seed N`, `engine.boot_seed` shows it and the saved state holds it. Set `g_rngSeed` to N to replay that run.
- Any other value pins a deterministic replay. Set it in the console. MoTech saves it in `config.cfg`.
- The GameMod `reseed` hook is mandatory. It restarts every random sequence, Shared and Local, from the seed. It runs at boot, when `g_rngSeed` changes and on each reset. A change and a reset are tick inputs, so they apply at the top of the next tick.
- At each scenario start the game or demo script runs `rng_reset`, or calls `motech_engine_reset_rng`.

### Generator

`include/motech/rng.h` holds one SplitMix64 generator, `MoTechRng`, and its helpers for both layers. The caller owns the state. `motech_rng_seed` starts a sequence from the seed and a 64 bit key.

The helpers cover whole number ranges, exact odds, unit, ranged, centered and triangular floats and weighted picks. A refused call writes nothing and draws nothing. Each `@vector` line in the header is a known answer that every platform MUST reproduce.

### Shared

Shared holds everything the simulation decides. Its record, `MoTechSharedRandom` in `include/motech/shared_random.h`, lives inside the simulation state.

- `reseed` calls `motech_shared_random_start`. The simulation calls `motech_shared_random_advance` once at the top of each fixed tick.
- Code that a predicted input command can reach MUST use `motech_shared_random_keyed`. The same seed, step, entity and tag give the same draws in any call order.
- World code passes the current step. Predicted participant code passes the sequence number of its input command.
- Each call site has its own tag from an enum of the game.
- Host only code uses the one stream from `motech_shared_random_authority`. A client and a replay of predicted commands MUST NOT draw from it.
- A save, a packet or a state hash uses `motech_shared_random_write`: 24 bytes that are equal on every platform. `motech_shared_random_read` restores them.

Shared draws happen only in fixed ticks, so a display at 37, 60 or 984 Hz never perturbs them.

### Local

Local holds everything one screen draws, such as client, UI and renderer effects. Each module keeps its own `MoTechRng`. `reseed` seeds it with the key that `motech_rng_key` makes from a label of the module.

A Local sequence is never saved with the match. Local code MUST NOT include `motech/shared_random.h`.

### Proof

The seed alone is not enough. A scenario also needs the same content packs, config, save fixture, fixed rate and input sequence. The clock and uninitialized memory MUST NOT feed the simulation.

`motech_conformance_rng` proves the engine contract. See [GameModConformance](GameModConformance). It cannot see inside a game. Each game proves its own repro with `motech_conformance_proof`.

## Side by side evidence

Side by side comparisons cover rendering graphics and GUI only. Every comparison pairs two builds under the same scenario.

- Left is the baseline: the reference build or the original console.
- Right is the native build with the same content and settings.

Both sides use the same seed, inputs, config and save fixture, as far as the baseline allows. Note every setting the baseline cannot match.

- Stills: trigger each one on an exact simulation tick offset, never on a sleep. See [tick triggered stills](ParityCapture#tick-triggered-stills).
- Boundary: capture code lives in the harness only. A release binary holds none.
- Saves: load one seeded Controller Pak or PS2 Memory Card fixture on both sides, separate from the host config.
- Sweeps: capture every weapon and asset in high and low detail.
- Capture: record both sides the same way, fullscreen and at matching video quality. Never record the native side in a floating window.
- Menus: capture every menu and submenu, in every combination of choices that changes what is shown. Walk all combinations in one continuous session and never restart from scratch between menus.
- Photos: individual PNG files, shown in a grid of two columns with each pair on one row.
- Clips: quick demo clips of the seeded scenarios, H.264 video with AAC audio in MP4, written faststart. Check each file with `ffprobe`.
- Never build contact sheets.

A reader judges what is drawn: scene rendering, HUD, menus, text, layout and art. A difference is either a defect to fix or an intended change that is written down with its reason. Sound, controls and timing are checked outside these pairs.

## Display timing and mouse look

Display interrupt timing and a stick emulated mouse cause jitter. A port MUST leave both before Stable first light, ahead of any graphics shim removal.

- The tick clock alone starts a tick. A VI or VBlank interrupt MUST NOT start a tick, a picture or an audio refill.
- Recompiled code that still waits for a display interrupt gets it as an event of the tick. The interrupt never drives the clock.
- Each input poll passes raw mouse counts to `motech_look_mouse`. A tick takes the turn with `motech_look_consume`. See [look](src/look/look.md).
- `motech_mouse_to_stick` is a bridge for a port that cannot set its view angles yet. It MUST be gone at Stable first light.

## Order of work

Each step ends with evidence. The steps have names and no numbers. Phase numbers belong to [CakeUnbake Phases](https://github.com/MoAttic/CakeUnbake/blob/main/docs/Phases.md), which holds the gate of each.

- Baseline: record menu photos, detail sweeps and demo clips once, then freeze them. Later cycles reuse them with `KEEP_REF=1`.
- Determinism: move game randomness to the seed contract. Run one scenario twice and get the same result.
- Timing and look: meet the section above. Stable first light closes here.
- Contract: move onto the GameMod contract and pass `motech_conformance_run_all` and the [size and rate matrix](ParityCapture#size-and-rate-matrix).
- Parity: pair the native build with the frozen baseline. A PS2 port also meets its [field pacing budgets](ParityCapture#ps2-field-pacing-budgets).
- Cleanup: remove console quirks one at a time, in Phases 3 to 6, and compare again after each.

## Mechanisms that enforce parity

- The fixed timestep loop runs the simulation at one rate at any display refresh. `motech_conformance_timing` checks this.
- The seed contract makes a scenario repeatable.
- The boot contract refuses a game that misses a callback or a console command.
- The pack integrity gate rejects content that does not match the edition catalog.
- The conformance suite runs in CI, so a regression stops at the change that caused it.
- `motech_guard`, run with the config of the game through `motech_enable_guardrails`, rejects bare rate, resolution and aspect numbers that tie a game to old hardware.

## Look and feel

Refactoring MAY remove the limits of the original hardware: fixed frame rates, fixed resolutions, retrace counting and storage workarounds. Timing, controls, sound, layout and art MUST still match the baseline. Paired evidence for graphics and GUI, with the other checks above, is what gives the confidence to change the code underneath.

## Standalone decompilations

A standalone decompilation keeps zero dependency on MoTech. It documents its matching parity separately, in its own repository. The steps above apply to builds that run on MoTech.
