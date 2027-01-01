[Up](Home.md)

# Parity And Phases

A native build refactored on MoTech MUST behave like the build it replaces. This page describes how that is proven. It applies to the baseline of any original console. The capture rules in full are in [ParityCapture](ParityCapture).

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

## Checked by number

[CakeUnbake Native UI and GFX](https://github.com/MoAttic/CakeUnbake/blob/main/docs/NativeUiGfx.md#6-side-by-side-parity-evidence) holds the picture pairs, which are for the eye. Behavior and assets are checked by number, and never by a reading of two sources side by side.

- [CakeUnbake Port Parity](https://github.com/MoAttic/CakeUnbake/blob/main/docs/PortParity.md) holds the check. A port adds one case for each scene.
- The reference side is the original program in an emulator with a software renderer. It steps whole pictures, so [tick triggered stills](ParityCapture#tick-triggered-stills) hold there too.
- Measure close to the subject. An original program MAY let an actor far from the player sleep, and a sleeping one looks broken.
- Compare the light on a surface beside its texture. Equal texture files with another light still look wrong.

## Display timing and mouse look

Display interrupt timing and a stick emulated mouse cause jitter. [CakeUnbake Phases](https://github.com/MoAttic/CakeUnbake/blob/main/docs/Phases.md) holds the gate.

- The tick clock alone starts a tick. A VI or VBlank interrupt MUST NOT start a tick, a picture or an audio refill.
- Recompiled code that still waits for a display interrupt gets it as an event of the tick. The interrupt never drives the clock.
- Each input poll passes raw mouse counts to `motech_look_mouse`. A tick takes the turn with `motech_look_consume`. See [look](src/look/look.md).
- Each reading of a gyro passes through `motech_gyro_integrate` into `motech_look_turn`, beside the mouse and the stick. See [gyro](src/gyro/gyro.md).
- `motech_mouse_to_stick` is a bridge for a port that cannot set its view angles yet. It MUST be gone at Stable first light.

## Order of work

[CakeUnbake Phases](https://github.com/MoAttic/CakeUnbake/blob/main/docs/Phases.md) holds the porting steps and the exit gate of each.

## Mechanisms that enforce parity

- The fixed timestep loop runs the simulation at one rate at any display refresh. `motech_conformance_timing` checks this.
- The seed contract makes a scenario repeatable.
- The boot contract refuses a game that misses a callback or a console command.
- The pack integrity gate rejects content that does not match the edition catalog.
- The conformance suite runs in CI, so a regression stops at the change that caused it.
- `motech_guard`, run with the config of the game through `motech_enable_guardrails`, rejects bare rate, resolution and aspect numbers that tie a game to old hardware.

## Look and feel

[CakeUnbake Native UI and GFX](https://github.com/MoAttic/CakeUnbake/blob/main/docs/NativeUiGfx.md) holds the parity gates.

## Standalone decompilations

[CakeUnbake Standalone Decomp](https://github.com/MoAttic/CakeUnbake/blob/main/docs/StandaloneDecomp.md) holds the boundary of a decompilation.
