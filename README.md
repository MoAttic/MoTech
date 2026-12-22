# MoTech

MoTech is a shape forcing micro game engine framework in the direction of Quake and GoldSrc.

## Features

- Quake 3 console and cvars.
- Layered base and mod packs.
- Versioned C23 plugin ABI.
- Executable conformance suite.
- OS agnostic, `-lm` only.

## Tenets

- Modules MUST obey a four tier acyclic graph.
- Boot MUST fail fast and MUST NOT fall back silently.
- Core MUST stay OS agnostic and MUST NOT add third party dependencies.
- Code MUST build clean in strict ISO C23 with zero warning suppressions.
- Tests MUST stay deterministic and MUST finish under 100 ms.
- Specs MUST be generated from code and verified in CI.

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
