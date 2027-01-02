# Compiles and passes of the GPU

Both are a part of the [profiler plugin](README.md).

## Compiles of shaders and pipelines

The GL and the SDL3 devices time each shader and pipeline that they make. A game that makes its own marks it:

```c
MOTECH_PROFILE_COMPILE_BEGIN(zone, "Pipeline Compile", MOTECH_PROFILE_TAG_RENDER);
/* make the pipeline */
MOTECH_PROFILE_COMPILE_END(zone, MOTECH_PROFILE_PIPELINE);
```

A compile is cold. Add `MOTECH_PROFILE_WARM` only with a proof that a cache had the result, such as the creation feedback of Vulkan, which `motech_vulkan_compile_bits` reads. GL and SDL3 do not tell, so theirs are cold. Lavapipe never reports a hit, so the tests prove a warm compile with feedback that they write themselves.

The zone shows in the tree who asked for the compile and how much memory it took. `calls.txt`, each frame line and `metrics.txt` have the counts and times of both kinds.

## Budgets in a test

`motech/frame_budget.h` holds each frame of play to a most of draws, passes, readbacks, pipeline creates, texture binds, cold and warm compiles, compile time, wall time and CPU time. Its meter is bound in place of this plugin.

```c
MoTechFrameCost budget = motech_frame_budget_unlimited();
budget.of[MOTECH_PROFILE_DRAWS] = 900;
budget.of[MOTECH_PROFILE_READBACKS] = 0;
budget.of[MOTECH_PROFILE_COLD_COMPILES] = 0;
/* create the meter, bind motech_frame_meter_api(meter), load the level */
motech_frame_meter_play(meter, true);
/* play */
CHECK_EQ(motech_frame_meter_result(meter, &report), MOTECH_OK);
```

`motech_frame_report_text` gives the line for the log. A renderer that does not count a measure is never over its limit, so look at the peak of the report once.

## Passes of a Vulkan device

`motech_profiler_vulkan` times passes with timestamps. Configure with `-DMOTECH_PROFILER_VULKAN=ON`, link the target beside the plugin, make one timer and name the passes:

```c
rc = motech_vulkan_passes_frame(timer, commands); /* once a frame, outside a render pass */
MOTECH_VULKAN_PASS_BEGIN(timer, commands, shadows, "Shadow Draw");
/* record the pass */
MOTECH_VULKAN_PASS_END(timer, commands, shadows);
```

No call waits for the GPU. The times arrive when the place of the frame is used again, so call `motech_vulkan_passes_collect` on an idle device before the run ends. `calls.txt` sums each pass and the trace has a track `GPU`.

With `VK_EXT_calibrated_timestamps` the passes stand on the clock of the CPU, and the distance from the submit to the pass is the lag of the GPU. Without it a pass has its time but no place in the trace. `test_vulkan_passes` holds the times to the tick on a driver that it plays, and `vulkan_check` runs on lavapipe, the software driver of Mesa.

## Passes of an OpenGL context

The GL device of the engine times each pass and its show by itself, as `Pass Draw` and `Picture Show`. A driver without `GL_TIMESTAMP` gives it a name only in a picture with one pass or the show alone. A game that draws in the same context links `motech_profiler_gl`, makes one timer and names its own passes:

```c
rc = motech_gl_passes_frame(timer); /* once a frame, before the first pass */
MOTECH_GL_PASS_BEGIN(timer, shadows, "Shadow Draw");
/* draw the pass */
MOTECH_GL_PASS_END(timer);
```

- It counts with `GL_TIME_ELAPSED`, in OpenGL ES 3.0 from `GL_EXT_disjoint_timer_query`. Without the extension the create returns `MOTECH_ERR_UNSUPPORTED`, and the marks take a null timer.
- No call waits. Late times are kept, and a frame without room goes untimed and returns `MOTECH_ERR_FULL`. A break of the GPU clock drops every frame in flight. A time longer than the time since its pass began is an error of the driver and is dropped too. Mesa gives one for the first query of a context.
- A driver that also counts `GL_TIMESTAMP` puts the passes on the track `GPU` of the trace. With another one a pass has its time but no place there.
- Passes do not overlap. One inside another is a part of it, and one inside the query of the GL device is lost. That query runs from the first list to the show.
- A GPU that draws in tiles may do the work of a pass behind a later one, so read a pass beside the whole time of the frame, which the GL device reports.

`test_gl_passes` holds the times to the nanosecond on a driver that it plays.

A device of another API sends its own times with `motech_profile_gpu_pass`.
