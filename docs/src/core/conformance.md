<!-- motech:generated, do not edit by hand -->
[Prev](config.md) | [Up](../../Home.md) | [Next](conformance_animation.md)

# conformance

Reusable E2E conformance and clean code checks that a GameMod links into its CTest suite. A GameMod MUST NOT skip a failing check.

- Module: `conformance`
- Header: `include/motech/conformance.h`
- Source: `src/core/conformance.c`

## Types

- `MoTechConformance`: Counts passed, failed and skipped checks and keeps the first failure text.
- `MoTechConformanceGpu`: Gives the table of the device and a callback that sets the output size of the next shows.
- `MoTechConformanceGpuSize`: Holds the output and the target that is stretched over it.
- `MoTechConformanceLink`: Gives the host and client tables with their configs and the address the client joins. A callback lets time pass. It waits for a socket backend and moves the clock of a loopback.
- `MoTechConformanceControllers`: Names the simulation, the BOT_AI controller that drives every participant, the mask of participants and the length.
- `MoTechConformanceSoak`: Sets the tier, the rate, the length, the peers, the seats per peer, the bots and the link faults.

## Functions

- `motech_conformance_init`: Zeroes the counters and sets the log callback.
- `motech_conformance_console`: Checks the console of the engine.
- `motech_conformance_engine`: Checks the boot and the GameMod contract of the engine.
- `motech_conformance_pack`: Checks pack layering on a scratch folder.
- `motech_conformance_input`: Checks the input map.
- `motech_conformance_ui`: Checks the UI math.
- `motech_conformance_physics`: Checks a Physics plugin table in worlds of its own.
- `motech_conformance_animation`: Checks an Animation plugin table.
- `motech_conformance_gpu`: Checks a GPU device table.
- `motech_conformance_gpu_size`: Checks one pair of sizes.
- `motech_conformance_gpu_rate`: Checks `shows` shows over `lists` lists, which are at most 254.
- `motech_conformance_net`: Checks a Network plugin table.
- `motech_conformance_render`: Checks a Renderer plugin table.
- `motech_conformance_scene`: Checks a Scene plugin table.
- `motech_conformance_lighting`: Checks that every lighting toggle acts, stays apart from the others and repeats.
- `motech_conformance_lighting_size`: Checks every lighting toggle at the middle pixel of a width by height frame.
- `motech_conformance_audio`: Checks an Audio plugin table.
- `motech_conformance_config`: Checks config save and load on the engine.
- `motech_conformance_timing`: Checks that the fixed step progression does not depend on the render cadence.
- `motech_conformance_viewport`: Checks the viewport math on surfaces built from ratios, never from fixed pixel sizes.
- `motech_conformance_shared_random`: Checks the generator, the distribution helpers and the shared record.
- `motech_conformance_rng`: Checks that the same seed reproduces the same draws and that no game ignores the seed.
- `motech_conformance_run_all`: Runs every check in one report.
- `motech_conformance_tick_rate`: Checks the tick rate and table functions and the rate of the engine.
- `motech_conformance_net_link`: Checks the link of a Network backend. An external backend runs it in its own suite.
- `motech_conformance_participant`: Checks the participant module.
- `motech_conformance_sim`: Checks that a title can run a sync tier.
- `motech_conformance_controllers`: Checks that every pass gives the commands and the state hash of the first pass after every tick. A failure names the pass, the first tick and the part that differ.
- `motech_conformance_rollback`: Checks the rollback module.
- `motech_conformance_session`: Checks the session module.
- `motech_conformance_netplay`: Checks all three netplay layers together under one set of link faults.

---

## Related

- Module: `conformance`
- Uses:
  - [sim](../../include/motech/sim.md)
  - [status](../../include/motech/status.md)
  - [animation](../animation/animation.md)
  - [audio](../audio/audio.md)
  - [config](config.md)
  - [conformance_proof](conformance_proof.md)
  - [engine](engine.md)
  - [fs](fs.md)
  - [gpu](../gpu/gpu.md)
  - [net](../net/net.md)
  - [vfs](../pack/vfs.md)
  - [participant](../participant/participant.md)
  - [physics](../physics/physics.md)
  - [render](../render/render.md)
  - [scene](../render/scene.md)
  - [rollback](../rollback/rollback.md)
  - [session](../session/session.md)
  - [ui](../ui/ui.md)
- Used By:
  - [conformance_animation](conformance_animation.md)
  - [conformance_lighting](conformance_lighting.md)
  - [conformance_net](conformance_net.md)
  - [conformance_physics](conformance_physics.md)
  - [conformance_proof](conformance_proof.md)
  - [conformance_rng](conformance_rng.md)
  - [conformance_timing](conformance_timing.md)
