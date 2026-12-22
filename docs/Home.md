# MoTech

Spec index for the MoTech ISO C23 micro game engine framework.

## Specs

- [Architecture](Architecture)
- [Guardrails](Guardrails)
- [PluginAbi](PluginAbi)
- [C23SafetyAndTesting](C23SafetyAndTesting)
- [GameModConformance](GameModConformance)
- [Meta](Meta)

<!-- motech:modules:begin -->
## Source Modules

- [PointerHazards](PointerHazards): every `@hazard` tag in public contracts.

- Audio
  - [Audio](Audio): audio, 7 functions, 5 types
- Core
  - [CoreConfig](CoreConfig): core, 18 functions, 1 types
  - [CoreConformance](CoreConformance): conformance, 13 functions, 1 types
  - [CoreConformanceNet](CoreConformanceNet): conformance, 0 functions, 0 types
  - [CoreConsole](CoreConsole): core, 27 functions, 0 types
  - [CoreCvar](CoreCvar): core, 13 functions, 3 types
  - [CoreEngine](CoreEngine): core, 18 functions, 5 types
  - [CoreFs](CoreFs): contracts, 3 functions, 2 types
  - [CorePlugin](CorePlugin): contracts, 8 functions, 3 types
  - [CoreStatus](CoreStatus): contracts, 1 functions, 1 types
  - [CoreVec3](CoreVec3): contracts, 8 functions, 1 types
- Input
  - [Input](Input): input, 18 functions, 6 types
- Net
  - [Net](Net): net, 3 functions, 7 types
- Pack
  - [PackValidate](PackValidate): pack, 0 functions, 0 types
  - [PackVfs](PackVfs): pack, 20 functions, 3 types
- Physics
  - [Physics](Physics): physics, 2 functions, 7 types
- Render
  - [Render](Render): render, 5 functions, 10 types
  - [RenderScene](RenderScene): render, 18 functions, 16 types
- Ui
  - [Ui](Ui): ui, 10 functions, 5 types
<!-- motech:modules:end -->
