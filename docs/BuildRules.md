[Up](Home)

# Build Rules of Games and Libraries

`motech_guard` checks the build of a game or a library with two families. A config turns them on in `checks`, by family or by rule id. See [Guardrails](Guardrails).

## Quality

- `quality.warnings`: the CMake files turn on `-Wall`, `-Wextra`, `-Wpedantic` and `-Werror`, or `/W4` and `/WX`.
- `quality.clang-tidy`: `.clang-tidy` names its checks and makes every warning an error.
- `quality.sanitizers`: `CMakePresets.json` has address and undefined behavior sanitizer presets, and a CI workflow runs one. A workflow runs one by `-fsanitize=`, by `--preset` with a sanitizer name, or by a job whose `strategy.matrix` lists a sanitizer under `preset` and reads `matrix.preset`.
- `quality.mocked-io`: a unit test calls no real file, socket, clock, process or window function. A unit test is a `*_test` source, or a `test_*` source under `tests/` or `test/`. A `std::filesystem` path value or `#include <filesystem>` is no finding. An operation that reads or changes the disk is one, also through an alias, a `using` line or a call with no qualifier. A file that defines its own `read`, `open` or other such name makes its calls without a qualifier local. `::read(` and `std::fopen(` stay findings, and a call into any other namespace is none.
- `quality.c23-header`: under profile `c23`, no header holds a C++ construct or a C++ include.
- `quality.stray-language`: the tree holds no scripting language file.

## Cache

These rules read the root `CMakeLists.txt` and `cmake/*.cmake`. They belong to a game port.

- `cache.thinlto`: ThinLTO has a cache folder, a `2g` policy and a job count.
- `cache.third-party-lto`: third party static libraries build with `-fno-lto`.
- `cache.pch`: precompiled headers are off around every `FetchContent_MakeAvailable`.
- `cache.revision`: no dependency revision comes from `git describe`.
- `cache.offline`: `FETCHCONTENT_FULLY_DISCONNECTED` is ON.

## The Guard of MoTech

The clean code rules read `src`, `tools/guard`, `include` and `plugins`, with `max_complexity` 12 and `duplicate_min_tokens` 60. The baseline is empty.
MoTech runs every quality rule but `quality.c23-header`, since `safety.h` serves C++ users and the Jolt plugin is C++.
