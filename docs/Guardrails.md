[Up](Home)

# Guardrails

All rules below are enforced by `motech_guard`, CMake, and CI with zero waivers. The guard is pure ISO C23, no scripts. It builds like the engine, runs under the sanitizers and passes its own rules.

## How the Guard Runs

- `tools/motech_guard.cfg` is the one tracked config. It names the folders, the language profile, the boundary marker, the baseline file, and the module graph. No command line flag selects a tree.
- `motech_guard <config>` checks. `motech_guard --baseline <config>` prints the baseline for the current debt. `motech_guard --generate-docs <config>` rewrites the generated docs.
- `motech_enable_guardrails(CONFIG <file>)` in `cmake/MoTechGuardrails.cmake` registers CTest `motech_guard`. A game that fetches MoTech passes its own tracked config.
- An unreadable file or folder fails the run and is named.
- Profile `c23` bans `#pragma once` and compiler extensions. `cpp` allows `#pragma once` and reads `.cc`, `.cpp`, `.cxx`, `.hh`, `.hpp` and `.inl` files.
- `checks` limits runs and `--baseline` to `graph plugins c23 docblocks docs hygiene colocated timing`, `clean` or a rule id. Absent runs all. Unknown fails.

## Module Dependency Graph

Dependencies MUST flow downward only.

- Contracts (`status.h`, `vec3.h`, `plugin.h`, `state.h`, `step.h`, `frame_ring.h`, `profiler.h`, `fs.h`, `text.h`, `src/core/{plugin,state,step,frame_ring,profiler,fs,fs_posix,fs_win32,text}.c`): ISO C23 stdlib and contracts only.
- Input (`motech_input`): contracts and `-lm` only.
- Random (`motech_rng`, module `rng`: `rng.h`, `shared_random.h`, `src/core/{rng,shared_random}.c`): contracts only. A game MAY link it without the engine.
- Core (`motech_core`): contracts, input and rng only. `src/core/engine.c` MAY include `motech/pack.h` for ABI dispatch only without linking `motech_pack`.
- Subsystems (`motech_pack`, `motech_ui`, `motech_render`, `motech_audio`, `motech_physics`, `motech_net`): contracts, core, and sole peer edge `motech_render -> motech_ui`.
- Netplay: `participant` uses contracts. `sim` uses contracts, participant and pack. `rollback` uses contracts, rng, core, participant and sim. `session` uses contracts, core, pack, net, participant and sim. `net` also uses rng for the loopback faults.
- Animation (`motech_animation`) and GPU (`motech_gpu`): contracts only.
- Navigation (`motech_nav`): contracts and pack, for the SHA-256 of the file it was baked for.
- Character blend (`motech_character_blend`): contracts, core, physics and animation.
- Leaves: `interp` and `viewport` use contracts. `look` and `seat` use contracts and input, and `prompt` adds seat. `pointer` uses contracts and viewport, `touch` adds input and `cursor` adds pack and render.
- Conformance (`motech_conformance`, external plugins): contracts, input, rng, core, subsystems, netplay and leaves downward.
- The graph, the header and source ownership, and the CMake links are checked against the `module`, `header`, and `source` records of the config. A cycle or an unclassified file fails.

## Encapsulation and OS Isolation

- Cross module `..` `#include` paths are forbidden.
- Public headers `include/motech/<name>.h` MUST start with `#ifndef MOTECH_<NAME>_H`.
- Non `static` functions in `src/` MUST start with `motech_`.
- Library code in `src/` MUST NOT call the stdio calls of the config, and only the `stdio_allow` file MAY call `fprintf`.
- Headers and `src/` MUST NOT include OS headers (`unistd.h`, `strings.h`, `pthread.h`, `dlfcn.h`, `fcntl.h`, `dirent.h`, `ftw.h`, `windows.h`, `winsock2.h`, `sys/*`, `mach/*`, `android/*`) or platform `#ifdef` checks. The `os_allow` files `src/core/fs_posix.c` and `src/core/fs_win32.c` are the sole host adapters, one per target system.

## Plugins

The `plugin_dir` of the config holds one folder for each default plugin.

- `plugin.public-headers-only`: a plugin includes a `motech/` header only when the config declares it.
- `plugin.own-folder`: a quoted include names a file of the same plugin and never climbs out. Others use angle brackets.
- `plugin.engine-names-plugin`: no file in `include` or `src` includes a plugin header, and the engine build never names the folder.
- `plugin.builds-alone`: each folder has a build file that takes `MOTECH_SOURCE_DIR` and never reaches `../`, and a public header `include/motech_<name>.h`.

## Bans and Bounds

- Banned APIs are the `banned_calls` list of the config: the unbounded string copies, the unchecked number parsers, `gets`, `scanf` and `sscanf`, `strtok`, `rand` and `srand`, `system`, `popen`, `tmpnam`, `mktemp`, and `alloca`.
- Banned random sources, also in `banned_calls`: `random`, `srandom`, `rand_r`, `drand48`, `erand48`, `lrand48`, `nrand48`, `mrand48`, `jrand48`, `srand48`, `seed48`, `lcong48`, `arc4random`, `arc4random_buf` and `arc4random_uniform`. Draw through `motech/rng.h`.
- Banned includes are the optional `banned_includes` list of the config, checked in header and source folders as `c23.banned-include`. MoTech bans `<random>`.
- Banned escape hatches: `__attribute__`, `__extension__`, `#pragma once`, `#pragma GCC/clang diagnostic`, `NOLINT`, `TODO`, `FIXME`, `XXX`, `HACK`.
- Bounds: headers `<= 400` lines, sources `<= 1050` lines, docs `<= 150` lines and `<= 8 KiB`.
- Public headers MUST carry `@module`. Public functions MUST carry `@behavior`.
- Docs: every source unit, and every header without one, has a generated page under `docs/src/` or `docs/include/`. A stale, missing, or leftover page fails.
- Public hygiene: no internal token, ruling citation, or game name in public files.
- Timing and resolution: code MUST NOT hold bare rates (`30.0`, `60.0`, `1000.0 / 60`, `16.66`, `33.33`), VI retrace floor clamps, bare pixel sizes (`284`, `222`, `320`, `240`, `480`, `360`, `640`, `1920`, `1080`) or bare aspects (`1.333`, `1.777`, `2.666`). Read the step from the engine and derive sizes with `motech/viewport.h`. A file that owns one declares the `boundary_marker` comment. Test fixtures are exempt.

## Clean Code Rules

One parse of every file under `clean_dirs` feeds a registry of rules. A rule is one judge and one entry.

- `clean.function-size`: at most 60 lines and 40 statements.
- `clean.function-complexity`: cyclomatic complexity at most 15 and nesting at most 4.
- `clean.cognitive-complexity`: at most 15.
- `clean.parameters`: at most 5.
- `clean.undocumented`: a `/** */` docblock on every function and every `struct`, `union`, or `enum` definition. A header prototype's counts.
- `clean.doc-signature`: the first sentence has at least 3 words, never restates the name, and every `@param` names a real parameter.
- `clean.repeated-literal`: a string of 4 or more characters repeats at most twice per file.
- `clean.magic-number`: a number other than 0, 1, 2, their float forms and 0.5 lives in a named `constexpr`, file scope `const`, or `enum`.
- `clean.env-forbidden`: the process environment is read only in the `env_allow` folders.
- `clean.commented-code`: no disabled code in comments.
- `clean.no-void-error-discard`: no `(void)` or `static_cast<void>` on a C library call that reports an error or a cut. It reads `suppress_dirs` too, tests included.
- Debt that predates a rule sits in `tools/guard_clean.baseline` as `rule path count`. The baseline only shrinks: a group that grows fails, as does a line above the real count.

## Colocated Tests

Each folder of `colocated_dirs`, with its subfolders, keeps every test beside its unit. The test of `name.c` is `name_test.c`. A test has the extension of its unit.

- `test.colocated-missing`: a source has no test beside it. A header alone needs none.
- `test.colocated-orphan`: a test has no source or header of its name beside it.
- `test.colocated-unlinked`: a test never includes its unit, such as `name.h` or `name.c`.
- `test.colocated-empty`: a configured folder holds no source.

## Content and Runtime

- Content sandboxing: pack paths MUST reject absolute paths, `..` traversal, symlinks escaping the pack root, and non-canonical extensions. Packs MUST NOT execute native code.
- Live reconfiguration: user-facing settings, graphics, audio, bindings, and pack changes MUST take effect live without process restarts.
