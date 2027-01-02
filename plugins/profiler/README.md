# Profiler plugin

The default profiler of MoTech for debug and profile builds. It times every function and zone by itself, as one tree of nested calls for each thread. A release build holds none of it.

- [Waits.md](Waits.md): which thread waits for which, and how long a handoff takes.
- [Gpu.md](Gpu.md): cold and warm compiles, frame budgets and the passes of a Vulkan device and an OpenGL context.
- [Cost.md](Cost.md): what a hook costs, and the proof that a release pays nothing.
- [Runs.md](Runs.md): own runs, Android, names of functions and the heap audit.

## Turn it on

1. Name the game once in its CMake, after the folder of the plugin is added. The engine is timed with it. A library of the game gets a line of its own.

   ```cmake
   motech_profiler_time(my_game)
   ```

2. Configure a Debug or RelWithDebInfo build with the one toggle.

   ```sh
   cmake -B build-profile -DCMAKE_BUILD_TYPE=RelWithDebInfo -DMOTECH_PROFILE=ON
   ```

3. Start the game with a folder for the results, and read `run-<process>-1/calls.txt` in it after the game ends. On Android [adb](Runs.md) does this.

   ```sh
   MOTECH_PROFILE_DIR=/tmp/profile ./my_game
   ```

The line in CMake stays in the game for good.

## The call tree

```
Thread 0 my_game
    total ms      self ms      %        calls  call
   16020.100        2.300  100.0            1  main
    9120.700       12.900   56.9          960    World Step [physics]
    9107.800     9107.800   56.9         1920      solve_contacts
```

- `total ms` is the time of all calls, and `self ms` is that time without the calls inside. The percentage is of the time of the thread.
- A name with an owner in brackets is a zone of `motech/profiler.h`. Every other one is a function.
- A function that an exception or `longjmp` left ends when the next function is called.
- A branch below 0.1% of its thread is in `spans.jsonl` alone.

## Output

- `calls.txt`: the trees, the calls with the most time of their own, the locks, the compiles and the GPU passes.
- `spans.jsonl`: a line for each frame and span. At the end a `Call` line for each row of each tree, a `Function` line for each function and zone, a `Wait` line for each lock and a `GpuPass` line for each pass.
- `metrics.txt`: OpenMetrics text with zones, heap and arena bytes by owner and render counters.
- `trace.json`: a Chrome trace, which Perfetto opens.

A function call gets a span when it lasts at least `call_min_ns`, 0.1 ms with the switch. A table without room keeps the time in the outer call, and the close returns `MOTECH_ERR_FULL`. A frame whose wall time is far above its CPU time waited, or the system stopped it. The totals are written by `motech_profiler_close`.

## Build

```sh
cmake -S plugins/profiler -B build-profiler -DMOTECH_SOURCE_DIR=/path/to/motech
cmake --build build-profiler
ctest --test-dir build-profiler --output-on-failure
```

It needs Linux on x86_64 or arm64, or Android. GCC 14, Clang 23 and the Clang of the NDK build it, and `ci/build` tests it with both of the first.
