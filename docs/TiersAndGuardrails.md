[Up](Home)

# Tiers and Guardrails

MoTech enforces architectural boundaries and C23 safety through `tools/guard.py`, CMake compiler flags, `clang-tidy`, and `motech_conformance`. No waiver mechanism exists.

## Four Tier Acyclic Model

Dependencies MUST flow strictly downward. A lower tier MUST NOT include or link a higher tier.

- **Tier 0 (Contracts and Primitives):** `status.h`, `vec3.h`, `plugin.h`, `fs.h`, `src/core/plugin.c`, `src/core/fs.c`. Depends only on ISO C23 standard headers and Tier 0.
- **Tier 1 (Core Runtime):** `cvar.h`, `input.h`, `console.h`, `config.h`, `engine.h`, `motech_core`, `motech_input`. Depends only on Tier 0 and Tier 1. `src/core/engine.c` MAY include `motech/pack.h` solely for the `MoTechPackApi` ABI table without linking `motech_pack`.
- **Tier 2 (Subsystem Shapes):** `motech_pack`, `motech_ui`, `motech_render`, `motech_audio`, `motech_physics`, `motech_net`. Depends only on Tier 0, Tier 1, and declared peer edges. The sole allowed Tier 2 peer edge is `motech_render -> motech_ui`.
- **Tier 3 (Conformance and External Plugins):** `motech_conformance` and external game or backend plugin repositories. Depends downward on Tiers 0 to 2. Third-party dependencies live outside MoTech behind Tier 2 C ABI headers.

## Module Encapsulation

- A source file MUST NOT use `..` in `#include` paths to reach another module's private headers.
- Every public header in `include/motech/<name>.h` MUST use the `#ifndef MOTECH_<NAME>_H` guard.
- Every non `static` C function in `src/` MUST start with `motech_`.
- Library code in `src/` MUST route logs through `MoTechLogFn` and MUST NOT call `printf`, `puts`, or `putchar`. Only the default fallback sink in `src/core/engine.c` MAY write to `stderr`.

## OS-Agnostic Isolation

- Headers in `include/motech/` and engine modules in `src/` MUST NOT include OS headers (`unistd.h`, `strings.h`, `pthread.h`, `sys/*`, `windows.h`, `android/*`) or use platform `#ifdef` branches (`_WIN32`, `__linux__`, `__APPLE__`, `__ANDROID__`).
- Host OS I/O MUST cross injectable seams (`MoTechFs`, `MoTechClockFn`, `MoTechLogFn`, and Tier 2 plugin tables). Only `src/core/fs.c` MAY hold the optional default host adapter.

## Banned C APIs and Escape Hatches

The guard refuses the following anywhere in `include/` or `src/`:

- Unsafe string, format, and conversion calls: `strcpy`, `strcat`, `sprintf`, `vsprintf`, `gets`, `scanf`, `sscanf`, `atoi`, `atol`, `atoll`, `atof`, `strtok`.
- Non-deterministic or unsafe host calls: `rand`, `srand`, `system`, `popen`, `tmpnam`, `mktemp`, `alloca`.
- Compiler extensions in C code: `__attribute__`, `__extension__`, `#pragma once`.
- Warning suppressions in code or tests: `#pragma GCC diagnostic`, `#pragma clang diagnostic`, `NOLINT`.
- Unfinished placeholders: `TODO`, `FIXME`, `XXX`, `HACK`.

## Size and Documentation Gates

- Public headers MUST stay at or under 400 lines. Source files MUST stay at or under 1050 lines.
- Every public header MUST declare `@module` and every public function MUST carry a `@behavior` docblock.
- Every Markdown page under `docs/` MUST stay at or under 150 lines and 8 KiB.
- `python3 tools/guard.py --check` verifies all rules above plus byte-exact 1:1 `docs/Source/` parity.
