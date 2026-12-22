<p align="center">
  <img src="docs/Artifacts/MoTechBanner.svg" alt="MoTech — Shape-Forcing Micro Game Engine" width="100%">
</p>

<p align="center">
  <a href="https://github.com/MoAttic/MoTech/actions/workflows/ci.yml"><img src="https://github.com/MoAttic/MoTech/actions/workflows/ci.yml/badge.svg" alt="CI"></a>
  <img src="https://img.shields.io/badge/ISO-C23-39c5cf.svg" alt="ISO C23">
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-MIT-3fb950.svg" alt="MIT License"></a>
  <a href="https://ko-fi.com/mo_alawi"><img src="https://img.shields.io/badge/Support-Ko--fi-ff5e5b.svg?logo=ko-fi&logoColor=white" alt="Support on Ko-fi"></a>
</p>

MoTech is a shape forcing micro game engine framework in the direction of Quake and GoldSrc. It defines clean versioned C23 plugin boundaries and executable guardrails while staying under 6K lines with zero third party dependencies.

## Features

- **Core chassis (`motech_core`, `motech_input`):** plugin registry, Quake 3 style console, cvars, `config.cfg` persistence, key/axis rebinding, and fixed timestep simulation loop.
- **Layered mod packs (`motech_pack`):** deterministic `base/` plus ordered `mods/<name>/` VFS with header validation for editable assets (`png`, `wav`, `mid`, `glb`, `json`).
- **Subsystem shapes (`motech_render`, `motech_audio`, `motech_ui`, `motech_physics`, `motech_net`):** pure C ABI contracts for scene/PBR rendering, audio mixing, 9 slice HUD layout, rigid body/ragdoll physics, and peer/channel networking.
- **Executable conformance (`motech_conformance`):** reusable CTest suite (`motech_conformance_run_all`) that proves a game or backend plugin obeys every engine contract.
- **Zero dependency, OS-agnostic footprint:** pure ISO C23 linking only `-lm` with injectable clock and filesystem seams; no OS headers, `#ifdef _WIN32`/`__linux__` branches, or bundled GPU, audio, windowing, physics, or socket backends.

## Tenets

- **4-tier acyclic dependency graph:** Tier 0 contracts, Tier 1 core runtime, Tier 2 subsystem shapes (`render -> ui` sole peer edge), Tier 3 conformance and external plugins. Upward or cross-module private includes fail CI.
- **Fail fast, zero silent fallbacks:** `motech_engine_boot` refuses missing console commands, missing GameMod callbacks, or unwired host services with an explicit status.
- **Zero-waiver C23 safety:** `-std=c23`, zero extensions, `-Werror` across Clang 23 (ASan/UBSan/LSan) and GCC 14, `clang-tidy`, `clang-format`, and `python3 tools/guard.py --check` banning unsafe C APIs, stdio leaks, and warning suppressions.
- **OS-agnostic by enforcement:** `tools/guard.py` bans OS headers (`unistd.h`, `windows.h`, `sys/*`, `pthread.h`, `strings.h`) and platform `#ifdef` branches across headers and modules; host filesystem/clock adapters live behind injectable seams.
- **Code-sourced 1:1 documentation:** every public symbol carries `@behavior` and generates `docs/Source/` verified byte-for-byte in CI.

<p align="center">
  <img src="docs/Artifacts/LayerArchitecture.svg" alt="MoTech 4-Tier Acyclic Dependency Model" width="100%">
</p>

## Users

- [MoAttic/MonkeyWars](https://github.com/MoAttic/MonkeyWars)
- [MoAttic/DutyFree2000](https://github.com/MoAttic/DutyFree2000)

## Quick Start

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DMOTECH_SANITIZE=ON
cmake --build build
ctest --test-dir build --output-on-failure
python3 tools/guard.py --check
```

## Documentation

Contracts and 1:1 module docs live in [docs/Home.md](docs/Home.md): [Architecture](docs/Architecture.md), [TiersAndGuardrails](docs/TiersAndGuardrails.md), [PluginAbi](docs/PluginAbi.md), [C23SafetyAndTesting](docs/C23SafetyAndTesting.md), [GameModConformance](docs/GameModConformance.md), and [Meta](docs/Meta.md).

## License

MIT. See [LICENSE](LICENSE).
