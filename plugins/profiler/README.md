# Profiler plugin

The default profiler of MoTech for debug and profile builds. It answers which code takes the time, which thread waits for which, what a cold compile costs, how long the GPU works on a pass, which owner holds the memory and what the renderer sends to the driver. A release build holds none of it.

It times every function and every zone by itself, as one tree of nested calls. No game adds a timing log to find out where the time goes.

## Turn it on

1. Name the game once in its CMake, after the folder of the plugin is added. The engine is timed with it. A library of the game gets a line of its own.

   ```cmake
   motech_profiler_time(my_game)
   ```

2. Configure a Debug or RelWithDebInfo build with the one toggle.

   ```sh
   cmake -B build-profile -DCMAKE_BUILD_TYPE=RelWithDebInfo -DMOTECH_PROFILE=ON
   ```

3. Start the game with a folder for the results, and read `run-<process>-1/calls.txt` in it after the game ends.

   ```sh
   MOTECH_PROFILE_DIR=/tmp/profile ./my_game
   ```

On Android adb turns a run on and off while the app runs. The folder is one that the app may write to.

```sh
adb shell setprop debug.motech.profile /data/data/com.example.game/files
# play
adb shell setprop debug.motech.profile off
adb shell 'run-as com.example.game sh -c "cat files/run-*/calls.txt"'
```

The line in CMake stays in the game for good. Without `MOTECH_PROFILE` it sets no option and leaves no symbol.

## The call tree

`calls.txt` has a tree for each thread, the longest call first, and below them the functions and zones with the most time of their own.

```
Calls of my_game, 16021.220 ms, 960 frames, 0 samples lost

Thread 0 my_game
    total ms      self ms      %        calls  call
   16020.100        2.300  100.0            1  main
   15988.400        1.100   99.8          960    play_frame
    9120.700       12.900   56.9          960      World Step [physics]
    9107.800     9107.800   56.9         1920        solve_contacts
```

- `total ms` is the time from the start to the end of all its calls, and `self ms` is that time without the calls inside it. The percentage is of the time of the thread.
- A name with an owner in brackets is a zone of `motech/profiler.h`. Every other one is a function.
- The time that the plugin takes itself is in neither. The call of the hook is, so a function of a few nanoseconds that runs millions of times looks slower than it is. Keep its source out:

  ```cmake
  motech_profiler_time(my_game EXCLUDE src/fixed_math.c)
  ```

  For one function write `[[gnu::no_instrument_function]]` before it.
- Clang leaves out a function that it puts into its caller. GCC times that one too, so its runs cost more.
- A function that an exception or `longjmp` left ends when the next function is called.
- A branch below 0.1% of its thread is in `spans.jsonl` alone.

## What a hook costs

`bench_hooks` measures it. These are the fastest of 3 runs of 7 rounds with 200000 calls on a Xeon at 2.60 GHz that other work shared, so a quiet machine is no slower. A slow run took up to 236 ns for the function and 305 ns for the zone.

| ns for each | GCC 14, no run | GCC 14, in a run | Clang 23, no run | Clang 23, in a run |
| --- | ---: | ---: | ---: | ---: |
| function without hooks | 1.8 | 0.9 | 1.8 | 1.5 |
| function with hooks | 7.2 | 142 | 11.6 | 136 |
| zone | 2.4 | 209 | 2.4 | 191 |
| free mutex, lock and unlock | 9.2 | 34 | 9.5 | 32 |

So 10000 timed calls in a frame add about 1.4 ms on this machine. A phone costs more: a game on an S21 Ultra took 128 ms for a frame with every function timed and 47.8 ms as a release, over 268 frames, and about 55 ms of that were put down to the hooks. Read the shares of the tree there and not the length of the frame, and take small functions out with `EXCLUDE`.

```sh
build-profiler/bench_hooks /tmp
```

## Waits for another thread

The linker sends every lock, condition, semaphore and join of the program to the plugin, as it does for the allocator. No game marks one.

- A lock that is free costs one try and is only counted.
- A lock that is held opens a zone with the owner `sync`, such as `Mutex Wait`, in the tree of the thread that waits. Its time is taken out of the work of the frame.
- The thread that gives the lock back leaves its number and the time. The wait then ends in a `Handoff` span that names both threads, and the trace draws an arrow between them.

`calls.txt` lists the locks by the time that threads waited for them, with the name of the variable:

```
Waits for another thread, 48211 locks were free
     wait ms   longest ms        waits     handoffs   handoff ms  what
     412.118       31.002          960          951        4.120  Mutex Wait g_world_lock
```

`handoff ms` is the time from the thread that gave the lock back to the one that went on. A long wait with a short handoff names a lock that is held too long. A long handoff names a system that wakes threads late.

It hears `pthread` mutexes, conditions, read write locks and joins, semaphores and the threads of C. `std::mutex` is one of these. `std::condition_variable` and `std::thread::join` call from inside the C++ library, so a game links that statically to have them too. A lock that is an atomic of the game is invisible, so mark its wait as a zone with `MOTECH_PROFILE_WAIT`. A queue without a lock marks both ends of a handoff with the address of the job:

```c
MOTECH_PROFILE_SEND(job); /* before the other thread can see it */
MOTECH_PROFILE_TAKE("Job Take", MOTECH_PROFILE_TAG_GAME, job);
```

The renderers mark `Picture Swap`, `Fence Wait` and `Readback Wait` the same way. No hook takes a lock: a thread that the system stops inside one stops no other, which `test_locks` proves.

## Compiles of shaders and pipelines

The GL and the SDL3 devices time each shader and pipeline that they make. A game that makes its own marks it:

```c
MOTECH_PROFILE_COMPILE_BEGIN(zone, "Pipeline Compile", MOTECH_PROFILE_TAG_RENDER);
/* make the pipeline */
MOTECH_PROFILE_COMPILE_END(zone, MOTECH_PROFILE_PIPELINE);
```

A compile is cold. Add `MOTECH_PROFILE_WARM` only with a proof that a cache had the result, such as the creation feedback of Vulkan, which `motech_vulkan_compile_bits` reads. GL and SDL3 do not tell, so theirs are cold. The zone shows in the tree who asked for the compile and how much memory it took. `calls.txt`, each frame line and `metrics.txt` have the counts and times of both kinds.

## Passes of the GPU

`motech_profiler_vulkan` times the passes of a Vulkan device with timestamps. Configure with `-DMOTECH_PROFILER_VULKAN=ON`, link the target beside the plugin, make one timer and name the passes:

```c
rc = motech_vulkan_passes_frame(timer, commands); /* once a frame, outside a render pass */
MOTECH_VULKAN_PASS_BEGIN(timer, commands, shadows, "Shadow Draw");
/* record the pass */
MOTECH_VULKAN_PASS_END(timer, commands, shadows);
```

No call waits for the GPU. The times arrive when the place of the frame is used again, so call `motech_vulkan_passes_collect` on an idle device before the run ends. `calls.txt` sums each pass and the trace has a track `GPU`. With `VK_EXT_calibrated_timestamps` the passes stand on the clock of the CPU, and the distance from the submit to the pass is the lag of the GPU. Without it a pass has its time but no place in the trace. `test_vulkan` runs on lavapipe, the software driver of Mesa.

A device of another API sends its own times with `motech_profile_gpu_pass`.

## Own runs


The switch uses fixed sizes. A game that wants its own starts a run itself:

```c
MoTechProfilerConfig config = {.table = MOTECH_TABLE_HEADER(MoTechProfilerConfig), /* every field */};
MoTechProfiler *profiler = nullptr;
int rc = motech_profiler_create(&config, &profiler);
rc = motech_profile_bind(motech_profiler_api(profiler));
/* run the game */
rc = motech_profile_unbind(motech_profiler_api(profiler));
rc = motech_profiler_close(profiler);
```

A debug key calls `motech_profiler_start(folder)` and `motech_profiler_stop()`, which use the sizes of the switch. Mark own work with the macros of `motech/profiler.h`. A game never includes the plugin header anywhere else.

## Output

- `calls.txt`: the call trees for a reader.
- `spans.jsonl`: one line for each frame and the spans that the verbosity asks for. At the end a `Call` line for each row of each tree, with its `ParentCall`, a `Function` line with the sums of each function and zone, longest self time first, a `Wait` line for each lock and a `GpuPass` line for each pass.
- `metrics.txt`: OpenMetrics text with zone histograms, heap and arena bytes by owner and render counters.
- `trace.json`: a Chrome trace of the frames that the configuration names. Perfetto opens it and shows the nesting over time.

A function call gets a span and a trace event when it lasts at least `call_min_ns`, 0.1 ms with the switch. A shorter one is in the tree alone, unless a span inside it names it as its parent. A table without room keeps the time in the outer call, and the close returns `MOTECH_ERR_FULL`.

The time that the plugin takes itself is taken out of the wall time of every zone and function, and stays in the length of a trace event. Each frame line names it. The CPU time keeps it. A frame whose wall time is far above its CPU time waited, or the system stopped it.

`metrics.txt`, `calls.txt` and the end of the other two files are written by `motech_profiler_close`.

## Android

It builds for `arm64-v8a`, `armeabi-v7a`, `x86_64` and `x86` with an NDK whose Clang is 21 or newer, and was built with r29 for API 26.

```sh
cmake -S plugins/profiler -B build-android -DMOTECH_SOURCE_DIR=/path/to/motech \
  -DCMAKE_TOOLCHAIN_FILE=$ANDROID_NDK_HOME/build/cmake/android.toolchain.cmake \
  -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26 -DCMAKE_BUILD_TYPE=RelWithDebInfo
```

- Give `out_dir` a new folder below the storage of the app, such as one below `SDL_GetAndroidInternalStoragePath` or `SDL_GetPrefPath`. It needs no permission. `adb shell run-as <package>` reads it from a debuggable app.
- The system ends an app in the background without a word. End the run before the app leaves the screen, or the totals are lost.

## Names of functions

The names come from the symbol table of the program or library, static functions included. A build that is not stripped needs nothing. Gradle strips the libraries of a debug app too, so keep their symbols in a profile build:

```groovy
android { packaging { jniLibs { keepDebugSymbols += "**/*.so" } } }
```

A stripped library gives its exported names, and `libgame.so+0x1a2b4` for every other function. The unstripped library of the same build names those:

```sh
llvm-symbolizer --obj=libgame.so 0x1a2b4
```

## Heap audit

The linker sends each allocator call of the program to the audit, and the innermost zone gives the owner. A shared library keeps its own calls, so a C++ game links the C++ library statically. Its `new` and `delete` then reach the audit too. A block from before the run, or from a shared library, counts as a foreign free.

## Budgets in a test

`motech/frame_budget.h` holds each frame of play to a most of draws, passes, readbacks, pipeline creates, texture binds, cold and warm compiles, compile time, wall time and CPU time. Its meter is bound in place of this plugin.

```c
MoTechFrameCost budget = motech_frame_budget_unlimited();
budget.of[MOTECH_PROFILE_DRAWS] = 900;
budget.of[MOTECH_PROFILE_READBACKS] = 0;
budget.of[MOTECH_PROFILE_COLD_COMPILES] = 0;
budget.of[MOTECH_PROFILE_COLD_COMPILE_NS] = 0;
/* create the meter, bind motech_frame_meter_api(meter), load the level */
motech_frame_meter_play(meter, true);
/* play */
CHECK_EQ(motech_frame_meter_result(meter, &report), MOTECH_OK);
```

`motech_frame_report_text` gives the line for the log. A renderer that does not count a measure is never over its limit, so look at the peak of the report once.

## Without the seam

With `MOTECH_PROFILE` at 0 a program that links this plugin gets no symbol, text or linker option of it. `test_release_holds_nothing` is such a program and looks for each unit of the plugin in itself. It also compares the code of a function with every mark with the same function without one, and both are equal byte for byte. A program that still starts a run does not link.

## Build

```sh
cmake -S plugins/profiler -B build-profiler -DMOTECH_SOURCE_DIR=/path/to/motech
cmake --build build-profiler
ctest --test-dir build-profiler --output-on-failure
```

It needs Linux on x86_64 or arm64, or [Android](#android). GCC 14, Clang 23 and the Clang of the NDK build it.
