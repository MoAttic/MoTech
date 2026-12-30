#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>

#include "check.h"
#include "motech/tick_input.h"

/* A poll thread against this thread as the simulation. The sanitizer build watches the handoff. */

static constexpr int CLICKS = 400;
static constexpr int FLOOD = 20000;
static constexpr uint32_t YIELDS = 64;
static constexpr MoTechTickRate RATE = {30, MOTECH_NS_PER_SECOND};

/** The calls that one thread has left for the other to wake up on. */
typedef struct Bell {
    pthread_mutex_t lock;
    pthread_cond_t rung;
    int calls;
} Bell;

typedef struct Shared {
    MoTechTickAccumulator *acc;
    int clicks; /* the clicks that each wait for their tick */
    int flood;  /* the clicks that follow without waiting */
    _Atomic int seen;
    _Atomic bool done;
    Bell recorded;  /* rung by the poll thread once the simulation has something to take */
    Bell committed; /* rung by the simulation once it took something */
} Shared;

/** Wakes the thread that waits for the bell, or lets its next wait pass. */
static void ring(Bell *bell) {
    CHECK_EQ(pthread_mutex_lock(&bell->lock), 0);
    bell->calls++;
    CHECK_EQ(pthread_cond_signal(&bell->rung), 0);
    CHECK_EQ(pthread_mutex_unlock(&bell->lock), 0);
}

/**
 * Lets the other thread run, and blocks until its bell in a long wait. A busy wait would spend the
 * CPU budget of the test while the system holds the other thread back. The first tries take no
 * lock, which would put the threads in an order and hide from the sanitizer that the handoff lacks
 * one.
 */
static void stand_by(Bell *bell, uint32_t *waits) {
    if ((*waits)++ < YIELDS) {
        sched_yield();
        return;
    }
    CHECK_EQ(pthread_mutex_lock(&bell->lock), 0);
    while (bell->calls == 0) {
        CHECK_EQ(pthread_cond_wait(&bell->rung, &bell->lock), 0);
    }
    bell->calls = 0;
    CHECK_EQ(pthread_mutex_unlock(&bell->lock), 0);
}

/** Records a level, again while the ring is full. */
static void record(Shared *shared, uint32_t button, bool down) {
    uint32_t waits = 0;
    int status = motech_tick_input_record(shared->acc, button, down);
    while (status == MOTECH_ERR_FULL) {
        ring(&shared->recorded);
        stand_by(&shared->committed, &waits);
        status = motech_tick_input_record(shared->acc, button, down);
    }
    CHECK_EQ(status, MOTECH_OK);
}

/* Each click waits until a tick has seen it, then the flood runs without waiting. */
static void *poll_thread(void *arg) {
    Shared *shared = arg;
    for (int i = 0; i < shared->clicks; i++) {
        record(shared, 0, true);
        record(shared, 0, false);
        ring(&shared->recorded);
        uint32_t waits = 0;
        while (atomic_load(&shared->seen) <= i) {
            stand_by(&shared->committed, &waits);
        }
    }
    for (int i = 0; i < shared->flood; i++) {
        const uint32_t button = 1U + (uint32_t)i % 63U;
        record(shared, button, true);
        record(shared, button, false);
    }
    atomic_store(&shared->done, true);
    ring(&shared->recorded);
    return nullptr;
}

/** True when the snapshot follows from the buttons held at the commit before it. */
static bool follows(uint64_t held, const MoTechTickInput *input) {
    return input->active_in_window == (input->held_now | input->pressed_in_window) &&
           (input->held_now & ~held & ~input->pressed_in_window) == 0 &&
           (held & ~input->held_now & ~input->released_in_window) == 0;
}

/** Runs the poll thread against ticks and checks that every tick follows from the one before. */
static void hand_off(int waited, int flood) {
    Shared shared = {.acc = motech_tick_input_create(),
                     .clicks = waited,
                     .flood = flood,
                     .recorded = {PTHREAD_MUTEX_INITIALIZER, PTHREAD_COND_INITIALIZER, 0},
                     .committed = {PTHREAD_MUTEX_INITIALIZER, PTHREAD_COND_INITIALIZER, 0}};
    CHECK(shared.acc != nullptr);
    pthread_t poll;
    CHECK_EQ(pthread_create(&poll, nullptr, poll_thread, &shared), 0);
    uint64_t held = 0;
    uint64_t tick = 0;
    int clicks = 0;
    int broken = 0;
    uint32_t waits = 0;
    bool last = false;
    while (!last) {
        /* read before the commit, so the last commit drains what the poll thread left */
        last = atomic_load(&shared.done);
        MoTechTickInput input;
        CHECK_EQ(motech_tick_input_commit(shared.acc, RATE, &input), MOTECH_OK);
        broken += input.tick != tick++ || !follows(held, &input);
        held = input.held_now;
        if ((input.pressed_in_window & 1U) != 0) {
            atomic_store(&shared.seen, ++clicks);
        }
        if ((input.pressed_in_window | input.released_in_window) != 0) {
            ring(&shared.committed);
            waits = 0;
        }
        if (!last) {
            stand_by(&shared.recorded, &waits);
        }
    }
    CHECK_EQ(pthread_join(poll, nullptr), 0);
    CHECK_EQ(clicks, waited);
    CHECK_EQ(broken, 0);
    CHECK_EQ(held, 0U);
    motech_tick_input_destroy(shared.acc);
}

static void clicks_part(void) {
    hand_off(CLICKS, 0);
}

static void flood_part(void) {
    hand_off(0, FLOOD);
}

int main(int argc, char **argv) {
    test_begin();
    static const TestPart parts[] = {{"clicks", clicks_part}, {"flood", flood_part}};
    test_run_part(argc, argv, parts, sizeof(parts) / sizeof(parts[0]));
    return test_finish();
}
