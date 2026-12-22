[Up](Home)

# Tiers and Guardrails

All rules below are enforced by `tools/guard.py --check`, CMake, and CI with zero waivers.

## Dependency Tiers

Dependencies MUST flow downward only.

- Tier 0 (`status.h`, `vec3.h`, `plugin.h`, `fs.h`, `src/core/{plugin,fs}.c`): ISO C23 stdlib and Tier 0 only.
- Tier 1 (`motech_core`, `motech_input`): Tier 0 and Tier 1 only. `src/core/engine.c` MAY include `motech/pack.h` for ABI dispatch only without linking `motech_pack`.
- Tier 2 (`motech_pack`, `motech_ui`, `motech_render`, `motech_audio`, `motech_physics`, `motech_net`): Tier 0, Tier 1, and sole peer edge `motech_render -> motech_ui`.
- Tier 3 (`motech_conformance`, external plugins): Tiers 0 to 2 downward.

## Encapsulation and OS Isolation

- Cross module `..` `#include` paths are forbidden.
- Public headers `include/motech/<name>.h` MUST start with `#ifndef MOTECH_<NAME>_H`.
- Non `static` functions in `src/` MUST start with `motech_`.
- Library code in `src/` MUST NOT call `printf`, `puts`, `putchar`, or `fprintf` (sole exception: default `stderr` sink in `src/core/engine.c`).
- Headers and `src/` MUST NOT include OS headers (`unistd.h`, `strings.h`, `pthread.h`, `sys/*`, `dirent.h`, `ftw.h`, `windows.h`, `android/*`) or platform `#ifdef` checks. Sole isolated host adapter: `src/core/fs.c`.

## Bans and Bounds

- Banned APIs: `strcpy`, `strcat`, `sprintf`, `vsprintf`, `gets`, `scanf`, `sscanf`, `atoi`, `atol`, `atoll`, `atof`, `strtok`, `rand`, `srand`, `system`, `popen`, `tmpnam`, `mktemp`, `alloca`.
- Banned escape hatches: `__attribute__`, `__extension__`, `#pragma once`, `#pragma GCC/clang diagnostic`, `NOLINT`, `TODO`, `FIXME`, `XXX`, `HACK`.
- Bounds: headers `<= 400` lines, sources `<= 1050` lines, docs `<= 150` lines and `<= 8 KiB`.
- Public headers MUST carry `@module`; public functions MUST carry `@behavior`.
