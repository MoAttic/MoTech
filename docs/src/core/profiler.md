<!-- motech:generated, do not edit by hand -->
[Prev](plugin.md) | [Up](../../Home.md) | [Next](rng.md)

# profiler

The profiler seam of debug and profile builds. Code marks zones, frames, arenas and counters through the macros of this header. With MOTECH_PROFILE at 0 every macro is an empty expression, evaluates no argument and leaves no symbol, string or branch in the build. A sample MUST NOT reach a simulation.

- Module: `contracts`
- Header: `include/motech/profiler.h`
- Source: `src/core/profiler.c`

## Types

- `MoTechProfileTag`: Names one owner in every zone, arena and allocation.
- `MoTechProfileCounter`: Names one running sum. Bytes and calls are separate counters.
- `MoTechProfileCompile`: A compile makes a shader, or with PIPELINE a pipeline or a linked program. It is cold, or with WARM a cache had the result.
- `MoTechProfileFlag`: CPU also reads the thread CPU clock, which costs a system call at both ends. WAIT marks time that waits for the screen or for another thread and is taken out of the frame work.
- `MoTechProfileSite`: Holds the name, the file, the line, the owner and the flags.
- `MoTechProfilerApi`: zone_begin and zone_end nest on the calling thread. count adds to a counter. arena reports the bytes in use and the size of one arena. gpu_time takes the GPU time of a finished picture. frame_end closes the frame of the simulation thread. stack says that the calling thread is about to run on another stack, where null is its own one. Zones then nest on that stack, and the time away counts for no zone of the stack it left. now reads the wall clock of the profiler in nanoseconds. send says that the calling thread hands the thing at an address to another thread, and take that the calling thread got it. gpu_pass takes the time of one pass on the GPU and its start on the clock of now, where 0 is a start that nobody knows.

## Functions

- `motech_profile_api_check`: Returns MOTECH_OK when the prefix and every callback are right.
- `motech_profile_bind`: Sends every mark of the process to the table.
- `motech_profile_unbind`: Drops the table. Later marks do nothing.
- `motech_profile_zone_begin`: Sends zone_begin to the bound profiler and does nothing without one.
- `motech_profile_zone_end`: Sends zone_end to the bound profiler and does nothing without one.
- `motech_profile_count`: Sends count to the bound profiler and does nothing without one.
- `motech_profile_arena`: Sends arena to the bound profiler and does nothing without one.
- `motech_profile_gpu_time`: Sends gpu_time to the bound profiler and does nothing without one.
- `motech_profile_frame_end`: Sends frame_end to the bound profiler and does nothing without one.
- `motech_profile_stack`: Sends stack to the bound profiler and does nothing without one.
- `motech_profile_compile_begin`: Sends zone_begin to the bound profiler and returns its clock, or 0 without one.
- `motech_profile_compile_end`: Counts one shader or pipeline, one cold or warm compile and its time, then sends zone_end. The bits are those of MoTechProfileCompile.
- `motech_profile_send`: Sends send to the bound profiler and does nothing without one.
- `motech_profile_take`: Sends take to the bound profiler and does nothing without one.
- `motech_profile_gpu_pass`: Sends gpu_pass to the bound profiler and does nothing without one.
- `motech_profile_now`: Returns now of the bound profiler, or 0 without one.
- `motech_profile_gpu_breaks`: Adds one when the caller has seen a break, and returns the count. A time that began at another count is void.

---

## Related

- Module: `contracts`
- Uses:
  - [status](../../include/motech/status.md)
  - [plugin](plugin.md)
- Used By:
  - [audio](../audio/audio.md)
  - [engine](engine.md)
  - [tick](tick.md)
  - [frame_budget](../frame_budget/frame_budget.md)
  - [gl_look](../gpu/gl_look.md)
  - [gl_scene](../gpu/gl_scene.md)
  - [gl_shader](../gpu/gl_shader.md)
  - [gl_share](../gpu/gl_share.md)
  - [gl_skin](../gpu/gl_skin.md)
  - [gpu](../gpu/gpu.md)
  - [gpu_gl](../gpu/gpu_gl.md)
  - [gpu_soft](../gpu/gpu_soft.md)
