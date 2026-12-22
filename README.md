# MoTech

MoTech is a shape forcing micro game engine framework in the direction of Quake and GoldSrc.

## Features

- Core runtime: plugin registry, Quake 3 console, cvars, `config.cfg`, input bindings, fixed timestep loop.
- Layered pack VFS (`base/` plus `mods/<name>/`) with asset header validation.
- C23 plugin ABI contracts: renderer, audio, UI math, physics, network, and GameMod.
- Reusable E2E conformance suite (`motech_conformance_run_all`).
- Pure ISO C23 (`-lm` only), OS agnostic, zero third party dependencies.

## Tenets

- Four tier acyclic dependency graph enforced in CI.
- Fail fast boot with zero silent fallbacks.
- Strict ISO C23 (`-Werror`, sanitizers, `clang-tidy`, zero warning suppressions).
- Deterministic sub 100 ms in memory tests.
- Code sourced 1:1 specs verified in CI.

## Users

- [MoAttic/MonkeyWars](https://github.com/MoAttic/MonkeyWars)
- [MoAttic/DutyFree2000](https://github.com/MoAttic/DutyFree2000)

## Build

```sh
cmake -S . -B build -G Ninja -DMOTECH_SANITIZE=ON && cmake --build build && ctest --test-dir build
python3 tools/guard.py --check
```

## Documentation

[Wiki](docs/Home.md) | [MIT License](LICENSE)
