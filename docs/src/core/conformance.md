<!-- motech:generated, do not edit by hand -->
[Prev](config.md) | [Up](../../Home.md) | [Next](conformance_net.md)

# conformance

Reusable E2E conformance and clean code checks that a GameMod links into its CTest suite.

- Module: `conformance`
- Header: `include/motech/conformance.h`
- Source: `src/core/conformance.c`

## Types

- `MoTechConformance`: Counts passed, failed and skipped checks and keeps the first failure text.

## Functions

- `motech_conformance_init`: Zeroes the counters and sets the log callback.
- `motech_conformance_console`: Checks the console of the engine.
- `motech_conformance_engine`: Checks the boot and the GameMod contract of the engine.
- `motech_conformance_pack`: Checks pack layering on a scratch folder.
- `motech_conformance_input`: Checks the input map.
- `motech_conformance_ui`: Checks the UI math.
- `motech_conformance_physics`: Checks a Physics plugin table.
- `motech_conformance_net`: Checks a Network plugin table.
- `motech_conformance_render`: Checks a Renderer plugin table.
- `motech_conformance_scene`: Checks a Scene plugin table.
- `motech_conformance_audio`: Checks an Audio plugin table.
- `motech_conformance_config`: Checks config save and load on the engine.
- `motech_conformance_timing`: Checks that the fixed step progression does not depend on the render cadence.
- `motech_conformance_viewport`: Checks the viewport math on surfaces built from ratios, never from fixed pixel sizes.
- `motech_conformance_shared_random`: Checks the generator, the distribution helpers and the shared record.
- `motech_conformance_rng`: Checks that the same seed reproduces the same draws and that no game ignores the seed.
- `motech_conformance_run_all`: Runs every check in one report.

---

## Related

- Module: `conformance`
- Uses: [status](../../include/motech/status.md), [audio](../audio/audio.md), [config](config.md), [engine](engine.md), [fs](fs.md), [net](../net/net.md), [vfs](../pack/vfs.md), [physics](../physics/physics.md), [render](../render/render.md), [scene](../render/scene.md), [ui](../ui/ui.md)
- Used By: [conformance_net](conformance_net.md), [conformance_rng](conformance_rng.md), [conformance_timing](conformance_timing.md)
