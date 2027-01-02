<p align="center"><a href="https://github.com/MoAttic/CakeUnbake">unbake</a> | <a href="https://github.com/MoAttic/MoTech"><b>motech</b></a> | <a href="https://github.com/MoAttic/Shimmy">shimmy</a> | <a href="https://github.com/MoAttic/MoA">moa</a></p>

<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="docs/assets/motech-banner-dark.png">
    <source media="(prefers-color-scheme: light)" srcset="docs/assets/motech-banner-light.png">
    <img alt="MoTech" src="docs/assets/motech-banner-light.png" width="380">
  </picture>
</p>

MoTech is a shape forcing micro game engine framework.

## Features

- Console and cvars.
- Layered base and mod packs, with an [integrity audit](docs/PackIntegrity.md) at start.
- An in-game [content installer](docs/ContentInstaller.md) that adds ROMs of the player to a pack.
- Versioned C23 [plugin ABI](docs/PluginAbi.md).
- Default plugins for [physics](plugins/jolt/README.md), [animation](plugins/ozz/README.md) and [networking](plugins/netudp/README.md), each built on its own.
- Optional [SDL3 GPU presentation plugin](plugins/sdl3_gpu/README.md) that shows the finished picture of a game without a copy.
- Optional [SDL3 input plugin](plugins/sdl_input/README.md) with keyboard, mouse, gamepads, rumble and motion sensors, and a [gyro aim module](docs/src/gyro/gyro.md) in the engine.
- Optional [SDL3 gamepad speaker plugin](plugins/sdl_gamepad_speaker/README.md) for pads that show their speaker over USB.
- Optional [script plugin](plugins/moa/README.md) for sandboxed MoA behavior, covered by saves and rollback.
- Optional [achievement service plugin](plugins/retroachievements/README.md), kept out of the engine and of every game.
- Default Linux [profiler plugin](plugins/profiler/README.md) for debug builds, compiled out of a release.
- Executable [conformance suite](docs/GameModConformance.md).
- Shared [fuzz harness](docs/Fuzzing.md) with a report of the code that no input reached.
- OS agnostic core with no third party library.

## Tenets

- **Deterministic everything**: The same state, inputs and seed give the same next tick on every platform ([Architecture](docs/Architecture.md)).
- **One controller contract**: A local human, a remote peer, a bot and a recorded demo fill the same command, so a match that plays itself tests the whole game hands free ([Architecture](docs/Architecture.md)).
- **No restarts**: Players change settings, graphics, audio, bindings, and content packs live without restarting the process ([Architecture](docs/Architecture.md)).
- **Sandboxed content**: User and mod packs stay inside a read-only virtual file system of validated data formats only, never native code or host disk escapes ([Architecture](docs/Architecture.md), [Guardrails](docs/Guardrails.md)).
- **One-way modules**: Every library sits in a fixed acyclic dependency stack with no back edges and no platform code in the core ([Guardrails](docs/Guardrails.md)).
- **Fail fast**: Missing commands, callbacks, plugins, or broken assets return explicit errors on the spot instead of silent fallbacks ([Plugin ABI](docs/PluginAbi.md)).
- **Pure C23, zero baggage**: Core code builds clean as ISO C23 with no third party library under strict warnings, sanitizers, and `clang-tidy` with no warning suppressions ([C23 Safety and Testing](docs/C23SafetyAndTesting.md)).
- **Fast, truthful checks**: Each engine unit test has a 100 ms CPU budget, games and backend plugins prove compliance through the [conformance suite](docs/GameModConformance.md), and specs stay synced with code ([Meta](docs/Meta.md)).

## Projects

- [MoAttic/MonkeyWars](https://github.com/MoAttic/MonkeyWars)
- [MoAttic/DutyFree2000](https://github.com/MoAttic/DutyFree2000)

## Documentation

[Wiki](docs/Home.md) | [Architecture](docs/Architecture.md) | [Guardrails](docs/Guardrails.md) | [Plugin ABI](docs/PluginAbi.md) | [MIT License](LICENSE)
