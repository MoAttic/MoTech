[Up](Home)

# Guardrails

`motech_guard`, CMake and CI enforce these rules with zero waivers. The guard is pure ISO C23, no scripts. It builds and sanitizes like the engine and passes its own rules.

## How the Guard Runs

- `tools/motech_guard.cfg` is the one tracked config. It names the folders, the language profile, the boundary marker, the baseline file, and the module graph. No command line flag selects a tree.
- `motech_guard <config>` checks. `motech_guard --baseline <config>` prints the baseline for the current debt. `motech_guard --generate-docs <config>` rewrites the generated docs. `--tidy` and `--tidy-baseline` read a clang-tidy report from standard input, see [C23SafetyAndTesting](C23SafetyAndTesting).
- `motech_enable_guardrails(CONFIG <file>)` in `cmake/MoTechGuardrails.cmake` registers CTest `motech_guard`. A game that fetches MoTech passes its own tracked config.
- An unreadable file or folder fails the run.
- Profile `c23` bans `#pragma once` and compiler extensions. `cpp` allows `#pragma once` and reads `.cc`, `.cpp`, `.cxx`, `.hh`, `.hpp` and `.inl` files.
- `checks` names what runs and what `--baseline` covers: `graph plugins c23 docblocks docs hygiene colocated timing`, the families `clean`, `safety`, `boundary`, [quality and cache](BuildRules) and [milestone](MilestoneGates), or a rule id. Without it, or with an unknown name, a config fails.

## Module Dependency Graph

Dependencies MUST flow downward only.

- Contracts (`status.h`, `safety.h`, `vec3.h`, `plugin.h`, `state.h`, `step.h`, `picture_clock.h`, `frame_ring.h`, `profiler.h`, `fs.h`, `text.h`, `utf8.h`, `workers.h`, `achievement_observer.h` and `src/core` files): ISO C23 stdlib and contracts only.
- Input (`motech_input`): contracts and `-lm` only.
- Random (`motech_rng`, module `rng`: `rng.h`, `shared_random.h` and their `src/core` files): contracts only. A game MAY link it without the engine.
- Core (`motech_core`): contracts, input and rng only. `src/core/engine.c` MAY include `motech/pack.h` for ABI dispatch only without linking `motech_pack`.
- Subsystems (`motech_pack`, `motech_ui`, `motech_render`, `motech_audio`, `motech_physics`, `motech_net`): contracts, core, and sole peer edge `motech_render -> motech_ui`.
- Netplay: `participant` uses contracts. `sim` uses contracts, participant and pack. `rollback` uses contracts, rng, core, participant and sim. `session` uses contracts, core, pack, net, participant and sim. `net` also uses rng for the loopback faults.
- Animation (`motech_animation`) and GPU (`motech_gpu`): contracts only.
- Navigation (`motech_nav`): contracts and pack, for the SHA-256 of the file it was baked for.
- `motech_character`: contracts, core, pack, physics. `_blend` adds animation.
- Game modes (`motech_gamemode`: `gamemode.h`, `gamemode_hud.h`, `gamemode_state.h` and their `src/core` files): contracts and rng, for the keyed draws.
- Decals (`motech_decal`): contracts, physics and render.
- Leaves: `interp` and `viewport` use contracts. `look` and `seat` use contracts and input, `mouse_to_stick` uses contracts, and `prompt` adds seat. `pointer` uses contracts and viewport, `touch` adds input and `cursor` adds pack and render. `installer` uses contracts, core, pack and ui.
- Conformance (`motech_conformance`, external plugins): contracts, input, rng, core, subsystems, netplay and leaves downward.
- The graph, the header and source ownership, and the CMake links are checked against the `module`, `header`, and `source` records of the config. A cycle or an unclassified file fails.

## Encapsulation and OS Isolation

- Cross module `..` `#include` paths are forbidden.
- Public headers `include/motech/<name>.h` MUST start with `#ifndef MOTECH_<NAME>_H`.
- Non `static` functions in `src/` MUST start with `motech_`.
- Library code in `src/` MUST NOT call the stdio calls of the config, and only the `stdio_allow` file MAY call `fprintf`.
- Headers and `src/` MUST NOT include OS headers (`unistd.h`, `strings.h`, `pthread.h`, `dlfcn.h`, `fcntl.h`, `dirent.h`, `ftw.h`, `windows.h`, `winsock2.h`, `sys/*`, `mach/*`, `android/*`) or platform `#ifdef` checks. The `os_allow` files `src/core/fs_posix.c` and `src/core/fs_win32.c` are the sole host adapters.

## Plugins

The `plugin_dir` holds one folder for each plugin.

- `plugin.public-headers-only`: a plugin includes a `motech/` header only when the config declares it.
- `plugin.own-folder`: a quoted include names a file of the same plugin and never climbs out. Others use angle brackets.
- `plugin.engine-names-plugin`: no file in `include` or `src` includes a plugin header, and the engine build never names the folder.
- `plugin.engine-names-service`: no line or path of `include`, `src` or the engine build holds a word of `service_names`.
- `plugin.builds-alone`: each folder has a build file that takes `MOTECH_SOURCE_DIR` and never reaches `../`, and a public header `include/motech_<name>.h`.
- `plugin.lint-profile`: the build file of each plugin calls `motech_lint_profile`, so the plugin has the bounds traps in a player build.

## Bans and Bounds

- Banned APIs are the `banned_calls` list of the config: the unbounded string copies, the unchecked number parsers, `gets`, `scanf` and `sscanf`, `strtok`, `rand` and `srand`, `system`, `popen`, `tmpnam`, `mktemp`, and `alloca`.
- Banned random sources, also in `banned_calls`: `random`, `srandom`, `rand_r`, `drand48`, `erand48`, `lrand48`, `nrand48`, `mrand48`, `jrand48`, `srand48`, `seed48`, `lcong48`, `arc4random`, `arc4random_buf` and `arc4random_uniform`. Draw through `motech/rng.h`.
- Banned includes are the optional `banned_includes` list of the config, checked in header and source folders as `c23.banned-include`. MoTech bans `<random>`.
- Banned escape hatches: `__attribute__`, `__extension__`, `__inline__`, `#line`, `#pragma once`, `#pragma GCC/clang diagnostic`, `NOLINT`, `TODO`, `FIXME`, `XXX`, `HACK`. Only an `attribute_allow` file, here `motech/safety.h`, MAY hold `__attribute__`. No CMake file of the tree may pass `-w` or `-Wno-error`.
- Bounds: headers `<= 400` lines, sources `<= 1050` lines, docs `<= 150` lines and `<= 8 KiB`.
- Public headers MUST carry `@module`. Public functions MUST carry `@behavior`.
- `docs.authenticity-tag`: `@authenticity <kind>: <plain reason>` needs a known [kind](AuthenticityTaxonomy) and a reason. Unit pages list it.
- Docs: every source unit, and every header without one, has a generated page under `docs/src/` or `docs/include/`. A stale, missing, or leftover page fails.
- Public hygiene: no internal token or ruling citation in public files, and no name of a game or a console in a line or a path, joined to other words or not. `game_exempt` and `console_exempt` list the files that may.
- Timing and resolution: code MUST NOT hold bare rates (`30.0`, `60.0`, `1000.0 / 60`, `16.66`, `33.33`), VI retrace floor clamps, bare pixel sizes (`284`, `222`, `320`, `240`, `480`, `360`, `640`, `1920`, `1080`) or bare aspects (`1.333`, `1.777`, `2.666`). Read the step from the engine and derive sizes with `motech/viewport.h`. A file that owns one declares the `boundary_marker` comment. Test fixtures are exempt.

## Clean Code Rules

The `clean.*`, `safety.*` and `boundary.*` rules and the shrinking baseline are listed in [CleanCodeRules](CleanCodeRules).

- `boundary.canonical-options`: no host key or button opens the options of a port.

## Colocated Tests

Each folder of `colocated_dirs`, with its subfolders, keeps every test beside its unit. The test of `name.c` is `name_test.c`. A test has the extension of its unit.

- `test.colocated-missing`: a source has no test beside it. A header alone needs none.
- `test.colocated-orphan`: a test has no source or header of its name beside it.
- `test.colocated-unlinked`: a test never includes its unit, such as `name.h` or `name.c`.
- `test.colocated-empty`: a configured folder holds no source.

## Content and Runtime

- Content sandboxing: pack paths MUST reject absolute paths, `..` traversal, symlinks escaping the pack root, and non-canonical extensions. Packs MUST NOT execute native code.
- Live reconfiguration: user-facing settings, graphics, audio, bindings, and pack changes MUST take effect live without process restarts.
