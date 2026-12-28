#include "motech/tick_input.h"

#include <stdatomic.h>
#include <stddef.h>
#include <stdlib.h>

static_assert(ATOMIC_INT_LOCK_FREE == 2, "the accumulator needs lock free 32 bit atomics");
static_assert((MOTECH_TICK_EDGES_MAX & (MOTECH_TICK_EDGES_MAX - 1U)) == 0,
              "the ring index stays right when the counters wrap");

/* An edge is the button with this bit set for a press. */
static constexpr uint8_t PRESS = 0x80;

/**
 * A ring of edges from one writer to one reader. head and tail count edges and wrap. A slot belongs
 * to the writer until head passes it and to the reader until tail does.
 */
struct MoTechTickAccumulator {
    _Atomic uint32_t head;
    _Atomic uint32_t tail;
    uint8_t edges[MOTECH_TICK_EDGES_MAX];
    uint64_t recorded; /* levels, poll thread only */
    uint64_t held;     /* levels, simulation thread only */
    uint64_t tick;     /* simulation thread only */
};

MoTechTickAccumulator *motech_tick_input_create(void) {
    return calloc(1, sizeof(MoTechTickAccumulator));
}

void motech_tick_input_destroy(MoTechTickAccumulator *accumulator) {
    free(accumulator);
}

int motech_tick_input_record(MoTechTickAccumulator *accumulator, uint32_t button, bool down) {
    if (!accumulator || button >= MOTECH_TICK_BUTTONS_MAX) {
        return MOTECH_ERR_INVALID;
    }
    const uint64_t bit = UINT64_C(1) << button;
    if (((accumulator->recorded & bit) != 0) == down) {
        return MOTECH_OK;
    }
    const uint32_t head = atomic_load_explicit(&accumulator->head, memory_order_relaxed);
    const uint32_t tail = atomic_load_explicit(&accumulator->tail, memory_order_acquire);
    if (head - tail == MOTECH_TICK_EDGES_MAX) {
        return MOTECH_ERR_FULL;
    }
    accumulator->edges[head % MOTECH_TICK_EDGES_MAX] = (uint8_t)(button | (down ? PRESS : 0U));
    atomic_store_explicit(&accumulator->head, head + 1U, memory_order_release);
    accumulator->recorded ^= bit;
    return MOTECH_OK;
}

int motech_tick_input_commit(MoTechTickAccumulator *accumulator, MoTechTickRate rate,
                             MoTechTickInput *out) {
    if (!accumulator || !out || !motech_tick_rate_valid(rate)) {
        return MOTECH_ERR_INVALID;
    }
    MoTechTickInput input = {.tick = accumulator->tick++,
                             .fixed_dt = (double)rate.period_ns / (double)rate.ticks /
                                         (double)MOTECH_NS_PER_SECOND};
    /* head is read once, so a busy poll thread cannot hold the tick here */
    const uint32_t head = atomic_load_explicit(&accumulator->head, memory_order_acquire);
    uint32_t tail = atomic_load_explicit(&accumulator->tail, memory_order_relaxed);
    for (; tail != head; tail++) {
        const uint8_t edge = accumulator->edges[tail % MOTECH_TICK_EDGES_MAX];
        const uint64_t bit = UINT64_C(1) << (edge & ~(uint32_t)PRESS);
        if ((edge & PRESS) != 0) {
            input.pressed_in_window |= bit;
            accumulator->held |= bit;
        } else {
            input.released_in_window |= bit;
            accumulator->held &= ~bit;
        }
    }
    atomic_store_explicit(&accumulator->tail, tail, memory_order_release);
    input.held_now = accumulator->held;
    input.active_in_window = input.held_now | input.pressed_in_window;
    *out = input;
    return MOTECH_OK;
}
