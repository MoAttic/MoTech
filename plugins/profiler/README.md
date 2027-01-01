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

`metrics.txt` and the end of the other two files are written by `motech_profiler_close`.

## Android

It builds for `arm64-v8a`, `armeabi-v7a`, `x86_64` and `x86` with an NDK whose Clang is 21 or newer, and was built with r29 for API 26.

```sh
cmake -S plugins/profiler -B build-android -DMOTECH_SOURCE_DIR=/path/to/motech \
  -DCMAKE_TOOLCHAIN_FILE=$ANDROID_NDK_HOME/build/cmake/android.toolchain.cmake \
  -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26 -DCMAKE_BUILD_TYPE=RelWithDebInfo
```

- Give `out_dir` a new folder below the storage of the app, such as one below `SDL_GetAndroidInternalStoragePath` or `SDL_GetPrefPath`. It needs no permission. `adb shell run-as <package>` reads it from a debuggable app.
- The system ends an app in the background without a word. Close the run when the app leaves the screen, or the totals are lost.
- There are no function times, since the NDK has no XRay runtime. Zones, counters, memory owners and the trace are all there.

## Function times

Build the game with Clang 23 and `-fxray-instrument`. Then make the map that names the functions and pass its path in `function_map`:

```sh
llvm-xray extract --symbolize game -o game.map
```

Clang leaves small functions out. `-fxray-instruction-threshold` moves the bound.

## Heap audit

The linker sends each allocator call of the program to the audit, and the innermost zone gives the owner. A shared library keeps its own calls, so a C++ game links the C++ library statically. Its `new` and `delete` then reach the audit too. A block from before the run, or from a shared library, counts as a foreign free.

## Budgets in a test

`motech/frame_budget.h` holds each frame of play to a most of draws, passes, readbacks, pipeline creates, texture binds, wall time and CPU time. Its meter is bound in place of this plugin.

```c
MoTechFrameCost budget = motech_frame_budget_unlimited();
budget.of[MOTECH_PROFILE_DRAWS] = 900;
budget.of[MOTECH_PROFILE_READBACKS] = 0;
budget.of[MOTECH_PROFILE_PIPELINE_CREATES] = 0;
/* create the meter, bind motech_frame_meter_api(meter), load the level */
motech_frame_meter_play(meter, true);
/* play */
CHECK_EQ(motech_frame_meter_result(meter, &report), MOTECH_OK);
```

`motech_frame_report_text` gives the line for the log. A renderer that does not count a measure is never over its limit, so look at the peak of the report once.

## Without the seam

With `MOTECH_PROFILE` at 0 a program that links this plugin gets no symbol, text or linker option of it. `test_release_holds_nothing` is such a program and looks for each unit of the plugin in itself. A program that still starts a run does not link.

## Build

```sh
cmake -S plugins/profiler -B build-profiler -DMOTECH_SOURCE_DIR=/path/to/motech
cmake --build build-profiler
ctest --test-dir build-profiler --output-on-failure
```

It needs Linux on x86_64 or arm64, or [Android](#android). It also builds with GCC, without the function times.
