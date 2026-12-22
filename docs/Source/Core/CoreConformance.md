<!-- motech:generated, do not edit by hand -->
[Prev](CoreConfig) | [Up](Home) | [Next](CoreConformanceNet)

# CoreConformance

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
- `motech_conformance_run_all`: Runs every check in one report.

---

## Related

- Module: `conformance`
- Uses: [Audio](Audio), [CoreConfig](CoreConfig), [CoreEngine](CoreEngine), [CoreFs](CoreFs), [CoreStatus](CoreStatus), [Net](Net), [PackVfs](PackVfs), [Physics](Physics), [Render](Render), [RenderScene](RenderScene), [Ui](Ui)
- Used By: [CoreConformanceNet](CoreConformanceNet)
