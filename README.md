<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="docs/assets/motech-banner-dark.png">
    <source media="(prefers-color-scheme: light)" srcset="docs/assets/motech-banner-light.png">
    <img alt="MoTech" src="docs/assets/motech-banner-light.png" width="300">
  </picture>
</p>

MoTech is a shape forcing micro game engine framework.

## Features

- Quake 3 console and cvars.
- Layered base and mod packs.
- Versioned C23 [plugin ABI](docs/PluginAbi.md).
- Executable [conformance suite](docs/GameModConformance.md).
- OS agnostic core, `-lm` only.

## Tenets

- **Strict acyclic modules**: Every library sits in a fixed, cycle-checked dependency graph with no cross-module back edges ([Architecture](docs/Architecture.md), [Guardrails](docs/Guardrails.md)).
- **Fail fast on boot**: The engine refuses missing commands, callbacks, or host services with an explicit status instead of falling back silently ([Architecture](docs/Architecture.md), [Plugin ABI](docs/PluginAbi.md)).
- **OS agnostic and zero third-party deps**: Core code links only `-lm`, bans OS headers and platform `#ifdef` branches, and injects all host I/O through C function tables ([Guardrails](docs/Guardrails.md)).
- **Strict ISO C23 with no escape hatches**: Every file builds clean under hardened Clang and GCC warnings, sanitizers, and `clang-tidy`, with warning suppressions and unsafe legacy C APIs banned ([C23 Safety and Testing](docs/C23SafetyAndTesting.md)).
- **Fast deterministic verification**: Every game and plugin proves compliance through an in-memory [conformance suite](docs/GameModConformance.md) where every test finishes under 100 ms ([C23 Safety and Testing](docs/C23SafetyAndTesting.md)).
- **Specs stay synced with code**: Module docs mirror the exact source tree and are regenerated from header docblocks, with drift failing CI ([Meta](docs/Meta.md), [Guardrails](docs/Guardrails.md)).

## Projects

- [MoAttic/MonkeyWars](https://github.com/MoAttic/MonkeyWars)
- [MoAttic/DutyFree2000](https://github.com/MoAttic/DutyFree2000)

## Documentation

[Wiki](docs/Home.md) | [Architecture](docs/Architecture.md) | [Guardrails](docs/Guardrails.md) | [Plugin ABI](docs/PluginAbi.md) | [MIT License](LICENSE)
