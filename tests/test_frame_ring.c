#include "check.h"
#include "motech/frame_ring.h"
#include "weird.h"

/* Wraparound of the timing ring at weird capacities, the spike threshold and the refusals. */

enum { FRAMES = 984, ROOM = 419 };

static constexpr double SPIKE_SECONDS = 0.025;

/* What the hook saw last, and how often it ran. */
typedef struct Seen {
    uint64_t calls;
    MoTechFrameSample last;
} Seen;

static void on_spike(void *user, const MoTechFrameSample *sample) {
    Seen *seen = user;
    seen->calls++;
    seen->last = *sample;
}

static MoTechFrameSample g_samples[ROOM];

/* A ring of any capacity keeps exactly its last frames, newest first. */
static void check_wrap(size_t capacity) {
    MoTechFrameRing ring;
    CHECK_EQ(motech_frame_ring_init(&ring, g_samples, capacity, SPIKE_SECONDS), MOTECH_OK);
    CHECK_EQ(motech_frame_ring_count(&ring), 0u);
    MoTechFrameSample got = {.ticks = 7};
    CHECK_EQ(motech_frame_ring_sample(&ring, 0, &got), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(got.ticks, 7u);
    for (uint32_t f = 0; f < FRAMES; f++) {
        CHECK_EQ(motech_frame_ring_push(&ring, weird_fraction(f) / WEIRD_HZ_HIGH, f,
                                        weird_fraction(f + 1)),
                 MOTECH_OK);
        const size_t held = f + 1u < capacity ? f + 1u : capacity;
        CHECK_EQ(motech_frame_ring_count(&ring), held);
    }
    for (size_t age = 0; age < capacity; age++) {
        const uint32_t f = (uint32_t)(FRAMES - 1 - age);
        CHECK_EQ(motech_frame_ring_sample(&ring, age, &got), MOTECH_OK);
        CHECK_EQ(got.frame, f);
        CHECK_EQ(got.ticks, f);
        CHECK_EQ(got.seconds, weird_fraction(f) / WEIRD_HZ_HIGH);
        CHECK_EQ(got.alpha, weird_fraction(f + 1));
    }
    CHECK_EQ(motech_frame_ring_sample(&ring, capacity, &got), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(ring.frames, (uint64_t)FRAMES);
    CHECK_EQ(ring.spikes, 0u);
}

/* Only a frame strictly longer than the threshold is a spike, and the threshold changes live. */
static void test_spikes(void) {
    MoTechFrameRing ring;
    Seen seen = {0};
    CHECK_EQ(motech_frame_ring_init(&ring, g_samples, ROOM, SPIKE_SECONDS), MOTECH_OK);
    motech_frame_ring_set_hook(&ring, on_spike, &seen);
    CHECK_EQ(motech_frame_ring_push(&ring, 1.0 / WEIRD_HZ_HIGH, 1, 0.5), MOTECH_OK);
    CHECK_EQ(motech_frame_ring_push(&ring, SPIKE_SECONDS, 1, 0.5), MOTECH_OK);
    CHECK_EQ(seen.calls, 0u);
    CHECK_EQ(motech_frame_ring_push(&ring, nextafter(SPIKE_SECONDS, 1.0), 2, 0.25), MOTECH_OK);
    CHECK_EQ(seen.calls, 1u);
    CHECK_EQ(seen.last.frame, 2u);
    CHECK_EQ(seen.last.ticks, 2u);
    CHECK_EQ(seen.last.alpha, 0.25);
    CHECK_EQ(motech_frame_ring_push(&ring, 1.0 / WEIRD_HZ_LOW, 8, 0.0), MOTECH_OK);
    CHECK_EQ(seen.calls, 2u);

    CHECK_EQ(motech_frame_ring_set_threshold(&ring, 2.0 / WEIRD_HZ_LOW), MOTECH_OK);
    CHECK_EQ(motech_frame_ring_push(&ring, 1.0 / WEIRD_HZ_LOW, 1, 0.0), MOTECH_OK);
    CHECK_EQ(seen.calls, 2u);
    motech_frame_ring_set_hook(&ring, nullptr, nullptr);
    CHECK_EQ(motech_frame_ring_push(&ring, 1.0, 1, 1.0), MOTECH_OK);
    CHECK_EQ(seen.calls, 2u);
    CHECK_EQ(ring.spikes, 3u); /* counted without a hook too */
}

/* A refused call records nothing and changes nothing. */
static void test_refusals(void) {
    MoTechFrameRing ring = {.capacity = 37};
    CHECK_EQ(motech_frame_ring_init(nullptr, g_samples, ROOM, SPIKE_SECONDS), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_frame_ring_init(&ring, nullptr, ROOM, SPIKE_SECONDS), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_frame_ring_init(&ring, g_samples, 0, SPIKE_SECONDS), MOTECH_ERR_INVALID);
    const double bad[] = {0.0, -1.0, (double)NAN, (double)INFINITY};
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        CHECK_EQ(motech_frame_ring_init(&ring, g_samples, ROOM, bad[i]), MOTECH_ERR_INVALID);
    }
    CHECK_EQ(ring.capacity, 37u);

    CHECK_EQ(motech_frame_ring_init(&ring, g_samples, ROOM, SPIKE_SECONDS), MOTECH_OK);
    CHECK_EQ(motech_frame_ring_set_threshold(&ring, 0.0), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_frame_ring_set_threshold(nullptr, 1.0), MOTECH_ERR_INVALID);
    CHECK_EQ(ring.spike_seconds, SPIKE_SECONDS);
    CHECK_EQ(motech_frame_ring_push(nullptr, 0.0, 0, 0.0), MOTECH_ERR_INVALID);
    for (size_t i = 1; i < sizeof(bad) / sizeof(bad[0]); i++) {
        CHECK_EQ(motech_frame_ring_push(&ring, bad[i], 0, 0.0), MOTECH_ERR_INVALID);
        CHECK_EQ(motech_frame_ring_push(&ring, 0.0, 0, bad[i]), MOTECH_ERR_INVALID);
    }
    CHECK_EQ(motech_frame_ring_push(&ring, 0.0, 0, 1.5), MOTECH_ERR_INVALID);
    CHECK_EQ(ring.frames, 0u);
    CHECK_EQ(ring.spikes, 0u);
    CHECK_EQ(motech_frame_ring_sample(&ring, 0, nullptr), MOTECH_ERR_INVALID);
    MoTechFrameSample got = {.ticks = 7};
    CHECK_EQ(motech_frame_ring_sample(nullptr, 0, &got), MOTECH_ERR_INVALID);
    CHECK_EQ(got.ticks, 7u);
    for (size_t i = 1; i < sizeof(bad) / sizeof(bad[0]); i++) {
        CHECK_EQ(motech_frame_ring_set_threshold(&ring, bad[i]), MOTECH_ERR_INVALID);
    }
    CHECK_EQ(ring.spike_seconds, SPIKE_SECONDS);
}

/* A ring that was never started holds nothing and refuses a frame of any rate. */
static void test_zeroed_ring(void) {
    MoTechFrameRing ring = {0};
    MoTechFrameSample got = {.ticks = 7};
    CHECK_EQ(motech_frame_ring_push(&ring, 1.0 / WEIRD_HZ_LOW, 1, 0.5), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_frame_ring_push(&ring, 1.0 / WEIRD_HZ_HIGH, 1, 0.5), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_frame_ring_count(&ring), 0u);
    CHECK_EQ(motech_frame_ring_sample(&ring, 0, &got), MOTECH_ERR_NOT_FOUND);
    CHECK(ring.frames == 0 && ring.spikes == 0 && got.ticks == 7u);
}

int main(void) {
    test_begin();
    test_zeroed_ring();
    check_wrap(1);
    check_wrap((size_t)WEIRD_HZ_LOW);
    check_wrap(ROOM);
    test_spikes();
    test_refusals();
    return test_finish();
}
