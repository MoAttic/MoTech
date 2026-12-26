#include "motech/frame_ring.h"

#include <float.h>

/** True for a length that is finite and above 0. A NaN fails the first test. */
static bool threshold_ok(double seconds) {
    return seconds > 0.0 && seconds <= DBL_MAX;
}

int motech_frame_ring_init(MoTechFrameRing *ring, MoTechFrameSample *samples, size_t capacity,
                           double spike_seconds) {
    bool unusable = ring == nullptr || samples == nullptr || capacity == 0;
    if (unusable || !threshold_ok(spike_seconds)) {
        return MOTECH_ERR_INVALID;
    }
    *ring =
        (MoTechFrameRing){.samples = samples, .capacity = capacity, .spike_seconds = spike_seconds};
    return MOTECH_OK;
}

int motech_frame_ring_set_threshold(MoTechFrameRing *ring, double spike_seconds) {
    if (ring == nullptr || !threshold_ok(spike_seconds)) {
        return MOTECH_ERR_INVALID;
    }
    ring->spike_seconds = spike_seconds;
    return MOTECH_OK;
}

void motech_frame_ring_set_hook(MoTechFrameRing *ring, MoTechFrameSpikeFn fn, void *user) {
    ring->on_spike = fn;
    ring->user = user;
}

int motech_frame_ring_push(MoTechFrameRing *ring, double seconds, uint32_t ticks, double alpha) {
    /* a zeroed ring was never started, and its capacity of 0 must not reach the division */
    bool refused = ring == nullptr || ring->capacity == 0 || !(seconds >= 0.0);
    refused = refused || seconds > DBL_MAX || !(alpha >= 0.0);
    if (refused || alpha > 1.0) {
        return MOTECH_ERR_INVALID;
    }
    const MoTechFrameSample sample = {
        .frame = ring->frames, .seconds = seconds, .alpha = alpha, .ticks = ticks};
    ring->samples[ring->frames % ring->capacity] = sample;
    ring->frames++;
    if (seconds > ring->spike_seconds) {
        ring->spikes++;
        if (ring->on_spike != nullptr) {
            ring->on_spike(ring->user, &sample);
        }
    }
    return MOTECH_OK;
}

size_t motech_frame_ring_count(const MoTechFrameRing *ring) {
    return ring->frames < ring->capacity ? (size_t)ring->frames : ring->capacity;
}

int motech_frame_ring_sample(const MoTechFrameRing *ring, size_t age, MoTechFrameSample *out) {
    if (ring == nullptr || out == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    if (age >= motech_frame_ring_count(ring)) {
        return MOTECH_ERR_NOT_FOUND;
    }
    *out = ring->samples[(ring->frames - 1 - age) % ring->capacity];
    return MOTECH_OK;
}
