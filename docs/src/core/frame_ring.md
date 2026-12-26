<!-- motech:generated, do not edit by hand -->
[Prev](engine.md) | [Up](../../Home.md) | [Next](fs.md)

# frame_ring

The timing ring of the last frames and its spike hook. The caller owns the storage, so no call of this header allocates. A sample is for the picture and the log and MUST NOT reach a simulation.

- Module: `contracts`
- Header: `include/motech/frame_ring.h`
- Source: `src/core/frame_ring.c`

## Types

- `MoTechFrameSample`: Holds the number of the frame since init, its length in seconds, the alpha it drew at and the fixed ticks it ran.
- `MoTechFrameSpikeFn`: Is called from motech_frame_ring_push for a frame longer than the threshold, after its sample is stored.
- `MoTechFrameRing`: Holds the storage of the caller, the count of all frames and spikes, the spike threshold in seconds and the hook.

## Functions

- `motech_frame_ring_init`: Keeps the last `capacity` frames in `samples` and counts a frame longer than spike_seconds as a spike.
- `motech_frame_ring_set_threshold`: Judges every later frame against the new threshold.
- `motech_frame_ring_set_hook`: Hands every later spike to the function, such as a log line.
- `motech_frame_ring_push`: Stores the sample over the oldest one once the ring is full. A frame strictly longer than the threshold counts as a spike and reaches the hook.
- `motech_frame_ring_count`: Returns the frames recorded, at most the capacity.
- `motech_frame_ring_sample`: Writes the sample that is `age` frames old, where 0 is the newest.

---

## Related

- Module: `contracts`
- Uses:
  - [safety](../../include/motech/safety.md)
  - [status](../../include/motech/status.md)
- Used By:
  - [engine](engine.md)
