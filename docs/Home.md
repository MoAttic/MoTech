# MoTech

Spec index for the MoTech ISO C23 micro game engine framework.

## Specs

- [Architecture](Architecture)
- [Guardrails](Guardrails)
- [PluginAbi](PluginAbi)
- [C23SafetyAndTesting](C23SafetyAndTesting)
- [GameModConformance](GameModConformance)
- [ParityAndPhases](ParityAndPhases)
- [Meta](Meta)

<!-- motech:modules:begin -->
## Source Modules

- [PointerHazards](PointerHazards.md): every `@hazard` tag in public contracts.

### include

- motech
  - [status](include/motech/status.md): contracts, 1 functions, 1 types
  - [vec3](include/motech/vec3.md): contracts, 8 functions, 1 types

### src

- audio
  - [audio](src/audio/audio.md): audio, 7 functions, 5 types
- core
  - [config](src/core/config.md): core, 18 functions, 1 types
  - [conformance](src/core/conformance.md): conformance, 17 functions, 1 types
  - [conformance_net](src/core/conformance_net.md): conformance, 0 functions, 0 types
  - [conformance_rng](src/core/conformance_rng.md): conformance, 0 functions, 0 types
  - [conformance_timing](src/core/conformance_timing.md): conformance, 0 functions, 0 types
  - [console](src/core/console.md): core, 27 functions, 0 types
  - [cvar](src/core/cvar.md): core, 14 functions, 5 types
  - [engine](src/core/engine.md): core, 23 functions, 5 types
  - [fs](src/core/fs.md): contracts, 4 functions, 2 types
  - [plugin](src/core/plugin.md): contracts, 8 functions, 3 types
  - [rng](src/core/rng.md): rng, 11 functions, 1 types
  - [shared_random](src/core/shared_random.md): rng, 6 functions, 1 types
- cursor
  - [cursor](src/cursor/cursor.md): cursor, 6 functions, 5 types
- input
  - [input](src/input/input.md): input, 18 functions, 6 types
- interp
  - [interp](src/interp/interp.md): interp, 11 functions, 3 types
- look
  - [look](src/look/look.md): look, 5 functions, 5 types
- net
  - [net](src/net/net.md): net, 6 functions, 7 types
- pack
  - [catalog](src/pack/catalog.md): pack, 15 functions, 12 types
  - [manifest](src/pack/manifest.md): pack, 0 functions, 0 types
  - [validate](src/pack/validate.md): pack, 0 functions, 0 types
  - [vfs](src/pack/vfs.md): pack, 29 functions, 5 types
- physics
  - [physics](src/physics/physics.md): physics, 2 functions, 7 types
- pointer
  - [pointer](src/pointer/pointer.md): pointer, 4 functions, 10 types
- prompt
  - [prompt](src/prompt/prompt.md): prompt, 6 functions, 3 types
- render
  - [render](src/render/render.md): render, 6 functions, 10 types
  - [scene](src/render/scene.md): render, 18 functions, 16 types
- seat
  - [seat](src/seat/seat.md): seat, 8 functions, 8 types
- touch
  - [touch](src/touch/touch.md): touch, 3 functions, 7 types
- ui
  - [font](src/ui/font.md): ui, 9 functions, 2 types
  - [font_data](src/ui/font_data.md): ui, 0 functions, 0 types
  - [ui](src/ui/ui.md): ui, 10 functions, 5 types
- viewport
  - [viewport](src/viewport/viewport.md): viewport, 10 functions, 4 types
<!-- motech:modules:end -->
