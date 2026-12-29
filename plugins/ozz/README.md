# ozz-animation plugin

The default Animation plugin of MoTech. It runs [ozz-animation](https://github.com/guillaumeblanc/ozz-animation) 0.17.0 behind `motech/animation.h`.

## Use

```c
MoTechOzz *ozz = nullptr;
int rc = motech_ozz_create(&ozz);
const MoTechAnimationApi *api = motech_ozz_api(ozz);
```

Register the table under `MOTECH_PLUGIN_ANIMATION`. A game never includes this header anywhere else.

## Build

```sh
cmake -S plugins/ozz -B build-ozz -DMOTECH_SOURCE_DIR=/path/to/motech
cmake --build build-ozz
ctest --test-dir build-ozz --output-on-failure
```

It needs a C23 and a C++20 compiler. The build fetches the library at a pinned commit. Built alone with `FETCHCONTENT_BASE_DIR` in the environment, it takes the source from that folder, where it lies once for every build. To build offline, set `FETCHCONTENT_SOURCE_DIR_OZZ` to a local copy.

## Equal bits

Sampling, blending and model matrices give equal bits on every processor, because the build selects the plain math of the library in place of its estimate instructions. A game may sample a pose at a whole tick and start a ragdoll of the saved match from it. The two solvers use trigonometry and give no such promise, so their output is for the picture only.

## Limits

- Clips are compressed. A sampled value differs from its key by a small rounding.
- A clip refuses a position or a scale beyond 65504, the end of its half float storage. A joint without keys counts with its rest value.
- A clip refuses a duration outside 1e-6 to 86400 seconds.
- A plugin is used from one thread at a time.
