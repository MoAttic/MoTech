# Draw bench

`draw_bench` times one kind of draw on the Vulkan driver of this machine, off screen and with no game. A change of a shader takes one command from the edit to the numbers.

```sh
sh ci/draw                     # every case
sh ci/draw pictures <folder>   # the same, and the picture of each case
sh ci/draw gate <malioc>       # the limits of limits.txt
build/draw/draw_bench compare before/wall_4.ppm after/wall_4.ppm
```

## Cases

`shaders/cases.txt` has a line for each case. The depth cases draw bodies into the tiles of a shadow atlas. The others fill 1280 by 720 pixels with one surface that has a normal map and fog.

- `wall_<n>`: a wall with a bake and n lamps. `_open` leaves out every shadow.
- `body_<n>` and `held_<n>`: a body, and a thing in the hand.
- `combiner` and `_combiner_`: the color comes from two cycles of `motech/combiner.h`.
- `over_solid` and `over_cutout`: four layers, the nearest one first.

The lamps, the bodies and the tiles are those of `motech_shadow_plan` and `motech_light_pack`, so the bench draws what a game would.

## Numbers

- `cpu`: processor time over all threads. Compare this one on a software driver, where wall time follows the load of the machine.
- `first`: the first picture with its pipeline.
- `held`: the memory that the process took for it.

Compare two commits on one machine, in turns. The same binary can differ by a fifth between two runs on a busy one.

## Shaders of a game

`sh ci/draw shaders <folder>` runs the SPIR-V of a game. The folder holds `cases.txt`, `stage_vert.spv`, `depth_vert.spv`, `depth_solid.spv`, a shader and a block for each case. A fragment shader reads eight images, two storage buffers and one uniform block in the sets of SDL3 GPU. `draw_bench.c` describes the block.

## Limits

`limits.txt` bounds the processor time of a case by that of a simpler one, the memory of its pipeline and, with the offline compiler of Arm, the cycles on two Mali GPUs. A shader that uses the stack fails.
