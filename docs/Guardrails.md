[Up](Home)

# Guardrails

All rules below are enforced by `tools/guard.py --check`, CMake, and CI with zero waivers.

## Module Dependency Graph

Dependencies MUST flow downward only.

- Contracts (`status.h`, `vec3.h`, `plugin.h`, `fs.h`, `src/core/{plugin,fs}.c`): ISO C23 stdlib and contracts only.
- Input (`motech_input`): contracts and `-lm` only.
- Core (`motech_core`): contracts and input only. `src/core/engine.c` MAY include `motech/pack.h` for ABI dispatch only without linking `motech_pack`.
- Subsystems (`motech_pack`, `motech_ui`, `motech_render`, `motech_audio`, `motech_physics`, `motech_net`): contracts, core, and sole peer edge `motech_render -> motech_ui`.
- Conformance (`motech_conformance`, external plugins): contracts, input, core, and subsystems downward.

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
- Timing and resolution lint: code MUST NOT hold bare rates (`30.0`, `60.0`, `1000.0 / 60`, `16.66`, `33.33`), VI retrace floor clamps, bare pixel sizes (`284`, `222`, `320`, `240`, `480`, `360`, `640`, `1920`, `1080`) or bare aspects (`1.333`, `1.777`, `2.666`). Read the step from the engine and derive sizes with `motech/viewport.h`. A file that owns such a number on purpose declares itself with the comment marker `motech:cartridge-boundary`. Test fixtures under `tests/`, `test/` or `fixtures/` and files named `test_*` are exempt. A GameMod repository runs `python3 tools/guard.py --game-root <dir>`.
- Clean code: `tools/guard_clean.py` plugs one parse of every `src/` C file into a registry of rules. A function stays at or under 60 lines and 40 statements, cyclomatic complexity 15, nesting 4 and 5 parameters. Every function and every `struct`, `union` or `enum` definition carries a `/** */` docblock. A public function that has a docblocked prototype in `include/` counts as documented. A string literal of 4 or more characters repeats at most twice in one file. Debt that predates a rule sits in `tools/guard_clean.baseline` as `rule path count`. The baseline only shrinks: a group that grows fails, and a line that is higher than the real count fails until it is lowered. A new rule is one judge function and one `register_rule` call. `python3 tools/guard_clean.py --measure DIR` prints telemetry for any C tree.
- Content sandboxing: pack paths MUST reject absolute paths, `..` traversal, symlinks escaping the pack root, and non-canonical extensions. Packs MUST NEVER execute native code.
- Live reconfiguration: user-facing settings, graphics, audio, bindings, and pack changes MUST take effect live without process restarts.
