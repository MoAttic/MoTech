<!-- motech:generated, do not edit by hand -->
[Prev](gpu_mesh.md) | [Up](../../Home.md) | [Next](gpu_raster.md)

# gpu_prewarm

The pace of a pipeline prewarm, which draws each state of a game once behind a loading bar. A driver compiles on the first draw of a state, for seconds where the processor draws, so a frame of the bar for every state costs more than the states do. Each frame carries as many states as fit in one step of the bar. A fast machine is done in a few frames and a slow one still moves the bar. It knows no clock and no device. Every time is in nanoseconds.

- Module: `gpu`
- Header: `include/motech/gpu_prewarm.h`
- Source: `src/gpu/gpu_prewarm.c`

## Functions

- `motech_gpu_prewarm_batch`: Returns as many as fit in `step_ns` at the pace of the last frame, which drew `count` states in `took_ns`. The first frame has no pace, which a count of 0 says, and carries one. After a frame that took no time the next one carries all that remain.
- `motech_gpu_prewarm_spent`: Returns true once `now_ns` is `budget_ns` or more past `start_ns`.

---

## Related

- Module: `gpu`
- Uses: none
- Used By: none
