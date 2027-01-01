# What the profiler costs

## In a run

`bench_hooks` measures what a hook of the [profiler plugin](README.md) costs for each call. These are the fastest of 6 runs with GCC 14 and 3 with Clang 23, each of 7 rounds with 200000 calls. The machine was a Xeon at 2.60 GHz that other work shared. Its slowest run took 236 ns for the function and 305 ns for the zone.

| ns for each | GCC, no run | GCC, in a run | Clang, no run | Clang, in a run |
| --- | ---: | ---: | ---: | ---: |
| function without hooks | 1.8 | 0.9 | 1.8 | 1.5 |
| function with hooks | 7.2 | 142 | 11.6 | 136 |
| zone | 2.4 | 209 | 2.4 | 191 |
| free mutex, lock and unlock | 9.2 | 34 | 9.5 | 32 |

So 10000 timed calls in a frame add about 1.4 ms on this machine.

```sh
build-profiler/bench_hooks /tmp
```

A phone costs more. A game on an S21 Ultra took 128 ms for a frame with every function timed and 47.8 ms as a release, over 268 frames. About 55 ms of the difference were put down to the hooks. Read the shares of the tree there and not the length of the frame.

The time that the plugin takes itself is in no total of the tree. The call of the hook is, so a function of a few nanoseconds that runs millions of times looks slower than it is. Keep its source out:

```cmake
motech_profiler_time(my_game EXCLUDE src/fixed_math.c)
```

For one function write `[[gnu::no_instrument_function]]` before it. Clang leaves out a function that it puts into its caller. GCC times that one too, so its runs cost more. GCC skips the headers of the C++ library, and Clang does not.

## In a release

With `MOTECH_PROFILE` at 0 a program that links this plugin gets no symbol, text or linker option of it. A program that still starts a run does not link.

- `test_timed_game` reads its own symbol table and finds no name of the profiler.
- `test_release_holds_nothing` looks for each unit of the plugin in itself. It also compares a function that has every mark with the same function without one, and both are equal byte for byte.
