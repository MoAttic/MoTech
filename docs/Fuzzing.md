[Up](Home)

# Fuzzing and Cold Spots

MoTech holds one fuzz contract on Clang libFuzzer, ASan, UBSan and llvm-cov. A game that fetches MoTech adds thin fuzz programs and copies no flag, script or harness.

## Seams

`tests/harness/fuzz.h` holds both seams. A fuzz program defines the constant `motech_fuzz_target` with one of them. The harness holds the entry point of libFuzzer.

- `MoTechFuzzParser` takes the bytes as they are. It serves files, packets and saves.
- `MoTechFuzzDriver` plays anything that takes steps, such as a match, a race, a puzzle or a menu. `open` starts a world and may take setup bytes, `step` plays one step and `close` ends the world.
- A step holds an action, the held, pressed and released buttons, four axes, a pointer and the elapsed seconds. A button keeps its level until a later step turns it.
- `parse` and `broken` return null while every promise holds, and else the name of the broken one. A broken promise stops the program as a crash does, so libFuzzer keeps the input.
- A driver MUST start from the same state every time and MUST NOT read a clock, so a kept input plays the same way again.

```c
#include "fuzz.h"
#include "save.h"

static const char *parse(const uint8_t *bytes, size_t size) {
    Save save;
    if (!save_read(bytes, size, &save)) {
        return nullptr;
    }
    return save.level < LEVEL_COUNT ? nullptr : "a save names a level";
}

static const MoTechFuzzParser PARSER = {.parse = parse};
const MoTechFuzzTarget motech_fuzz_target = {.parser = &PARSER};
```

A C++ program includes the header inside an `extern "C"` block, after its standard headers.

## CMake

`cmake/MoTechFuzz.cmake` comes with MoTech. Configure with `-DMOTECH_FUZZ=ON` and Clang on Linux. The fuzz build brings its own sanitizers, so a set `MOTECH_SANITIZE_FLAGS` stops the configure. It needs `llvm-cov`, `llvm-profdata` and `llvm-symbolizer` of the same LLVM.

```cmake
if(MOTECH_FUZZ)
  motech_fuzz_instrument(game_save)
  motech_fuzz_target(fuzz_save SOURCES fuzz_save.c COVERS game_save
                     SEEDS ${CMAKE_CURRENT_SOURCE_DIR}/seeds/save MOST_BYTES 4096)
endif()
```

- `motech_fuzz_instrument` puts the sanitizers and the counters into libraries of the game. The libraries of MoTech have them already.
- `COVERS` names static or object libraries. The program links them, and the report lists their functions alone.
- `SEEDS` names a folder with at least one tracked input. An input that broke a promise joins it with the fix.
- `MOST_BYTES` bounds an input. One step of a driver takes `MOTECH_FUZZ_STEP_BYTES` bytes.

## Runs

- The build target `motech_fuzz_smoke` runs each program for `MOTECH_FUZZ_SECONDS`, 10 when unset. Every program runs, and one finding fails the build. The input lies in `fuzz/work/<name>/findings` of the build folder.
- The build target `motech_fuzz_cold` runs the smoke, plays every kept input once and writes `fuzz/cold.txt`. The first line counts the functions that never ran. The rows below name each function with missed code, the most missed regions first. The report counts functions that no program links. A library in which nothing ran fails the build.
- To play one input again, give its path to the fuzz program.

## Local Unit Test Class

The fuzz programs are a unit test class beside the other unit tests. A person runs them on demand on their own machine. Fuzz testing does not run in CI: neither `ci/build` nor a hosted workflow starts a fuzz program or a cold-spot report.

```sh
sh tools/fuzz
```

It configures the `fuzz` preset, builds the programs in `tests/fuzz` and runs `motech_fuzz_cold` in `build/fuzz`. `JOBS` sets how many compilers run at once, 2 when unset. On Debian it needs `cmake`, `ninja-build`, `g++`, `clang-23`, `libclang-rt-23-dev` and `llvm-23`.

Run it after a change to a parser, a driver or the harness. CI does not build the programs in `tests/fuzz`, so this run is also what shows that they still compile. The harness itself has the unit test `tests/harness/fuzz_test.c`, which runs with the other unit tests.
