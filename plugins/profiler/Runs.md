# Runs of the profiler

## Own runs

The switch of the [profiler plugin](README.md) uses fixed sizes. A game that wants its own starts a run itself:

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

## Android

It builds for `arm64-v8a`, `armeabi-v7a`, `x86_64` and `x86` with an NDK whose Clang is 21 or newer, for API 26 and later.

```sh
cmake -S plugins/profiler -B build-android -DMOTECH_SOURCE_DIR=/path/to/motech \
  -DCMAKE_TOOLCHAIN_FILE=$ANDROID_NDK_HOME/build/cmake/android.toolchain.cmake \
  -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26 -DCMAKE_BUILD_TYPE=RelWithDebInfo
```

adb turns a run on and off while the app runs. The folder is one that the app may write to.

```sh
adb shell setprop debug.motech.profile /data/data/com.example.game/files
# play
adb shell setprop debug.motech.profile off
adb shell 'run-as com.example.game sh -c "cat files/run-*/calls.txt"'
```

The system ends an app in the background without a word. End the run before the app leaves the screen, or the totals are lost.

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
