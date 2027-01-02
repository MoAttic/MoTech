# Bench

`motech_bench` measures what each part of the engine takes and writes a JSON report. Every load does the same work in every run, so two commits compare on one machine.

```sh
sh ci/bench report bench.json   # every load, for numbers that are kept
sh ci/bench smoke               # a few steps of every load, each group within 100 ms of processor time
sh ci/bench race                # every load and the tests with threads under ThreadSanitizer
```

The report and the smoke run measure a player build: Clang 23, Release and the bounds traps on.

The draws of a GPU have a bench of their own in [draw](draw/README.md).

## Loads

The Tiny target has no GPU. Its loads draw on the processor alone:

- `tiny.scene`: a picture of 96 by 54 pixels of the shared scene renderer with a sun, two lamps and shadows.
- `tiny.raster`: 512 draws with a new state each and an overlay on the software device, at 256 by 144 pixels, on 1, 2, 4 and 8 threads.
- `tiny.scale`: a finished picture of 640 by 448 pixels that the software device stretches over an output of 1920 by 1080, on 1, 2, 4 and 8 threads.
- `tiny.frame`: physics, animation, sound and `tiny.raster` one after the other, on 1, 2 and 4 threads for the physics and the pixels.

The target loads measure the software device at the sizes of the targets. Each makes 512 draws with a new state each over the whole picture, with an overlay, on 1, 2, 4 and 8 threads. They run in the `tiny_raster` group. A smoke run leaves them out, since one picture of them is past its time.

- `target.raster_1080p`: 1920 by 1080, with a budget of 60 pictures a second, or 16666.667 us.
- `target.raster_2160p`: 3840 by 2160, with a budget of 120 pictures a second, or 8333.333 us.

The loads for machines with a GPU stand apart:

- `gpu.es30_one_state`: 512 draws with one state and an overlay on the OpenGL ES 3.0 device.
- `gpu.es30_mixed_state`: the same draws with a new state each.
- `gpu.frame`: physics, animation, sound and `gpu.es30_mixed_state` one after the other, on 1, 2 and 4 physics threads.
- `split.list`: the list of a split screen of 8 views, with 920 passes on one target and 2096 draws of 27 triangles, on the OpenGL ES 3.0 device.
- `split.light`: the cells of 8 views, a shadow plan for each of 16 actors with 8 eyes and 32 lights, and the rows of the lights.
- `nview.world_<n>`: one arena in n views, for 1, 4, 16 and 64 views that split 1280 by 720 pixels. Each view sees 162 static chunks and 128 parts of characters with three bones, and this load is the walk of MoTech World alone.
- `nview.gl_<n>`: the same with the list that a title records, 238 passes and 290 draws of 768 vertices for each view, on the OpenGL ES 3.0 device.
- `nview.soft_<n>`: the same on the software device with every pixel. Its digest covers the pixels. A smoke run leaves it out, and every load of more than 4 views.
- `split.frame`: a heap of 16 fallen people, animation, sound, `split.list` and `split.light` one after the other, on 1 and 4 physics threads.

Every target has these:

- `audio.mixer`: 32 voices for a sixtieth of a second.
- `audio.limiter`: four loud buses through the limiter to 16 bit, for a sixtieth of a second.
- `clock.picture`: 1000 steps of the picture clock on a display of 120 Hz with uneven wake ups.
- `tri_tree.coarse_plain` and `tri_tree.fine_plain`: 32 sweeps of a small box over a level mesh of 2048 and of 32768 triangles, where every triangle is tested.
- `tri_tree.coarse_tree` and `tri_tree.fine_tree`: the same sweeps through the box tree of `motech/tri_tree.h`. Their digests equal those of the plain loads, since both find the same triangles.
- `physics.jolt`: a tick with 24 falling people of 11 bones and 60 crates, on 1, 2 and 4 threads.
- `physics.fallen_heaped`: a tick of 4 steps at 240 Hz with 16 ragdolls that fall on one heap and then lie, in a world with room for 4096 bodies, on 1 and 4 threads. A round is 1200 ticks, or 20 seconds.
- `physics.fallen_spread`: the same with each ragdoll on its own.
- `animation.ozz`: 32 characters of 23 joints, each with two samples, a blend, a limb to a target and the model matrices.

The GL loads run on a driver that does nothing and counts its calls. Their time is the cost of the engine alone, without a driver or a GPU. A new GL profile is a new pair of rows in `load_gpu.c`.

## Report

- `mean_us`, `p50_us`, `p95_us` and `worst_us` are wall time. A step counts with its least time over all `rounds`, which leaves out most of the noise of other programs.
- `budget_us` is the time that the target of a load gives one picture. `budget` is `pass` when `worst_us` is no longer than it and `fail` when it is longer. Both are null for a load with no target. A `fail` does not fail the run. The verdict holds for the machine of the report alone.
- `schema` is 2.
- `cpu_us` is the processor time of a step over all threads.
- `rss_before_kib` and `rss_peak_kib` are the memory of the process before the load and at its peak.
- `counters` holds the size of the work of one step, such as the GL calls.
- `digest` covers the results. The run fails when two rounds or two thread counts give different ones.
- `load_average` tells how busy the machine was. Compare reports of one machine with enough free cores only.
