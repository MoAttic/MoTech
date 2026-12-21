# MoTech

MoTech is a small, modular ISO C23 engine library. The engine knows nothing about any game. Every game and every mod is a plugin behind a versioned C ABI.

## Guide

- [Architecture](Architecture) describes the modules, the boot path and the pack layout.
- [PluginAbi](PluginAbi) defines plugin kinds, ABI versions and the GameMod host table.
- [C23SafetyAndTesting](C23SafetyAndTesting) lists the compiler flags, sanitizers, lint and test rules.
- [GameModConformance](GameModConformance) explains how a GameMod proves compliance.
- [Meta](Meta) defines how to write and maintain these pages.

<!-- cakeunbake:modules:begin -->
## Modules

- [Original Bugs](OriginalBugs): every `@bug` tag of the code.
- [Pointer Hazards](PointerHazards): every `@hazard` tag of the code.

- Audio
  - [AudioAudio](AudioAudio): 16 functions, 2 types
- Core
  - [CoreConfig](CoreConfig): 32 functions, 3 types
  - [CoreConformance](CoreConformance): 29 functions, 1 type
  - [CoreConsole](CoreConsole): 42 functions, 2 types
  - [CoreCvar](CoreCvar): 14 functions, 2 types
  - [CoreEngine](CoreEngine): 36 functions, 1 type
  - [CoreFs](CoreFs): 10 functions, 0 types
  - [CoreInternal](CoreInternal): 1 function, 0 types
  - [CorePlugin](CorePlugin): 9 functions, 2 types
- Input
  - [InputInput](InputInput): 26 functions, 5 types
- Pack
  - [PackValidate](PackValidate): 19 functions, 1 type
  - [PackVfs](PackVfs): 25 functions, 5 types
- Physics
  - [PhysicsPhysics](PhysicsPhysics): 2 functions, 0 types
- Render
  - [RenderRender](RenderRender): 28 functions, 3 types
  - [RenderScene](RenderScene): 46 functions, 5 types
- Ui
  - [UiUi](UiUi): 12 functions, 0 types
<!-- cakeunbake:modules:end -->
