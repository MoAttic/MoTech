# MoTech

Spec index for the MoTech ISO C23 micro game engine framework.

## Specs

- [Architecture](Architecture)
- [TiersAndGuardrails](TiersAndGuardrails)
- [PluginAbi](PluginAbi)
- [C23SafetyAndTesting](C23SafetyAndTesting)
- [GameModConformance](GameModConformance)
- [Meta](Meta)

<!-- motech:modules:begin -->
## Source Modules

- [PointerHazards](PointerHazards): every `@hazard` tag in public contracts.

- Audio
  - [Audio](Audio): Tier 2, 7 functions, 5 types
- Core
  - [CoreConfig](CoreConfig): Tier 1, 18 functions, 1 types
  - [CoreConformance](CoreConformance): Tier 3, 13 functions, 1 types
  - [CoreConformanceNet](CoreConformanceNet): Tier 3, 0 functions, 0 types
  - [CoreConsole](CoreConsole): Tier 1, 27 functions, 0 types
  - [CoreCvar](CoreCvar): Tier 1, 13 functions, 3 types
  - [CoreEngine](CoreEngine): Tier 1, 18 functions, 5 types
  - [CoreFs](CoreFs): Tier 0, 3 functions, 2 types
  - [CorePlugin](CorePlugin): Tier 0, 8 functions, 3 types
  - [CoreStatus](CoreStatus): Tier 0, 1 functions, 1 types
  - [CoreVec3](CoreVec3): Tier 0, 8 functions, 1 types
- Input
  - [Input](Input): Tier 1, 18 functions, 6 types
- Net
  - [Net](Net): Tier 2, 3 functions, 7 types
- Pack
  - [PackValidate](PackValidate): Tier 2, 0 functions, 0 types
  - [PackVfs](PackVfs): Tier 2, 20 functions, 3 types
- Physics
  - [Physics](Physics): Tier 2, 2 functions, 7 types
- Render
  - [Render](Render): Tier 2, 5 functions, 10 types
  - [RenderScene](RenderScene): Tier 2, 18 functions, 16 types
- Ui
  - [Ui](Ui): Tier 2, 10 functions, 5 types
<!-- motech:modules:end -->
