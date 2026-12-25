#include <malloc.h>

#include "check.h"
#include "motech/frame_ring.h"
#include "weird.h"

/* The timing ring wraps many times and spikes without growing the heap. */

enum { ROOM = 37, FRAMES = 1999 };

/* The bytes of the heap in use. A sanitizer reports 0, so the plain builds judge this. */
static size_t heap_in_use(void) {
    struct mallinfo2 heap = mallinfo2();
    return heap.uordblks + heap.hblkhd;
}

static void on_spike(void *user, const MoTechFrameSample *sample) {
    *(uint64_t *)user += sample->ticks;
}

int main(void) {
    test_begin();
    static MoTechFrameSample samples[ROOM];
    MoTechFrameRing ring;
    uint64_t seen = 0;
    const size_t before = heap_in_use();
    CHECK_EQ(motech_frame_ring_init(&ring, samples, ROOM, 1.0 / WEIRD_HZ_HIGH), MOTECH_OK);
    motech_frame_ring_set_hook(&ring, on_spike, &seen);
    for (uint32_t f = 0; f < FRAMES; f++) {
        CHECK_EQ(motech_frame_ring_push(&ring, 1.0 / WEIRD_HZ_LOW, 1, 0.5), MOTECH_OK);
        MoTechFrameSample got;
        CHECK_EQ(motech_frame_ring_sample(&ring, motech_frame_ring_count(&ring) - 1, &got),
                 MOTECH_OK);
    }
    CHECK_EQ(heap_in_use(), before);
    CHECK_EQ(seen, (uint64_t)FRAMES);
    return test_finish();
}
