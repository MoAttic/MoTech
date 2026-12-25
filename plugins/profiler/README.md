# Profiler plugin

The default profiler of MoTech for debug and profile builds. It answers which code takes the time, which owner holds the memory and what the renderer sends to the driver. A release build holds none of it.

## Use

```c
MoTechProfilerConfig config = {.table = MOTECH_TABLE_HEADER(MoTechProfilerConfig), /* every field */};
MoTechProfiler *profiler = nullptr;
int rc = motech_profiler_create(&config, &profiler);
rc = motech_profile_bind(motech_profiler_api(profiler));
/* run the game */
rc = motech_profile_unbind(motech_profiler_api(profiler));
rc = motech_profiler_close(profiler);
```

Mark own work with the macros of `motech/profiler.h`. A game never includes the plugin header anywhere else.

## Output

- `spans.jsonl`: one line for each frame, the spans that the verbosity asks for and one line for each function, longest self time first.
- `metrics.txt`: OpenMetrics text with zone histograms, heap and arena bytes by owner and render counters.
- `trace.json`: a Chrome trace of the frames that the configuration names.

The time that the plugin takes itself is taken out of the wall time of every zone and function. Each frame line names it. The CPU time keeps it. A frame whose wall time is far above its CPU time waited, or the system stopped it.

## Function times

Build the game with Clang 23 and `-fxray-instrument`. Then make the map that names the functions and pass its path in `function_map`:

```sh
llvm-xray extract --symbolize game -o game.map
```

Clang leaves small functions out. `-fxray-instruction-threshold` moves the bound.

## Heap audit

The linker sends each allocator call of the program to the audit, and the innermost zone gives the owner. A shared library keeps its own calls, so a C++ game links the C++ library statically. Its `new` and `delete` then reach the audit too. A block from before the run, or from a shared library, counts as a foreign free.

## Build

```sh
cmake -S plugins/profiler -B build-profiler -DMOTECH_SOURCE_DIR=/path/to/motech
cmake --build build-profiler
ctest --test-dir build-profiler --output-on-failure
```

It needs Linux on x86_64 or arm64. It also builds with GCC, without the function times.
