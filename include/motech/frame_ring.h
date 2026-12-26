#ifndef MOTECH_FRAME_RING_H
#define MOTECH_FRAME_RING_H

#include <stddef.h>
#include <stdint.h>

#include "motech/safety.h"
#include "motech/status.h"

/**
 * @module The timing ring of the last frames and its spike hook. The caller owns the storage, so no
 * call of this header allocates. A sample is for the picture and the log and MUST NOT reach a
 * simulation.
 */

/**
 * The timing of one frame.
 * @behavior Holds the number of the frame since init, its length in seconds, the alpha it drew at
 * and the fixed ticks it ran.
 * @invariant A value is a plain copy with no hidden state. reserved is 0.
 */
typedef struct MoTechFrameSample {
    uint64_t frame;
    double seconds;
    double alpha;
    uint32_t ticks;
    uint32_t reserved;
} MoTechFrameSample;

/**
 * The hook of a frame spike.
 * @behavior Is called from motech_frame_ring_push for a frame longer than the threshold, after its
 * sample is stored.
 * @invariant The sample is valid during the call only.
 */
typedef void (*MoTechFrameSpikeFn)(void *user, const MoTechFrameSample *sample);

/**
 * The ring of the last frames.
 * @behavior Holds the storage of the caller, the count of all frames and spikes, the spike
 * threshold in seconds and the hook.
 * @invariant motech_frame_ring_init comes first and only the functions of this header change it.
 * frames and spikes may be read at any time.
 */
typedef struct MoTechFrameRing {
    MoTechFrameSample *samples MOTECH_COUNTED_BY(capacity);
    size_t capacity;
    uint64_t frames;
    uint64_t spikes;
    double spike_seconds;
    MoTechFrameSpikeFn on_spike;
    void *user;
} MoTechFrameRing;

/**
 * Starts an empty ring without a hook.
 * @behavior Keeps the last `capacity` frames in `samples` and counts a frame longer than
 * spike_seconds as a spike.
 * @invariant Returns MOTECH_ERR_INVALID and leaves the ring unchanged on a null ring or storage, a
 * capacity of 0 or a threshold that is not finite and above 0. The storage must outlive the ring.
 */
[[nodiscard]] int motech_frame_ring_init(MoTechFrameRing *ring, MoTechFrameSample *samples,
                                         size_t capacity, double spike_seconds);
/**
 * Changes the spike threshold.
 * @behavior Judges every later frame against the new threshold.
 * @invariant Returns MOTECH_ERR_INVALID and keeps the old one on a null ring or a threshold that is
 * not finite and above 0.
 */
int motech_frame_ring_set_threshold(MoTechFrameRing *ring, double spike_seconds);
/**
 * Sets the spike hook. A null function removes it.
 * @behavior Hands every later spike to the function, such as a log line.
 * @invariant Spikes are counted with or without a hook. The ring must not be null.
 */
void motech_frame_ring_set_hook(MOTECH_NONNULL(MoTechFrameRing *) ring, MoTechFrameSpikeFn fn,
                                void *user);
/**
 * Records one frame.
 * @behavior Stores the sample over the oldest one once the ring is full. A frame strictly longer
 * than the threshold counts as a spike and reaches the hook.
 * @invariant Returns MOTECH_ERR_INVALID and records nothing on a null or zeroed ring, seconds
 * that are negative or not finite or an alpha outside 0 to 1.
 */
int motech_frame_ring_push(MoTechFrameRing *ring, double seconds, uint32_t ticks, double alpha);
/**
 * The number of samples that the ring holds.
 * @behavior Returns the frames recorded, at most the capacity.
 * @invariant The ring must not be null.
 */
[[nodiscard]] size_t motech_frame_ring_count(MOTECH_NONNULL(const MoTechFrameRing *) ring);
/**
 * Reads one sample.
 * @behavior Writes the sample that is `age` frames old, where 0 is the newest.
 * @invariant Returns MOTECH_ERR_INVALID on a null argument and MOTECH_ERR_NOT_FOUND for an age that
 * the ring does not hold, and leaves out unchanged.
 */
[[nodiscard]] int motech_frame_ring_sample(const MoTechFrameRing *ring, size_t age,
                                           MoTechFrameSample *out);

#endif
