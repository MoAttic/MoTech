#include "check.h"
#include "motech/gpu_prewarm.h"

/* The pace of a prewarm on machines from a fast card to a processor that draws. */

constexpr uint64_t MS = 1000000;
constexpr uint64_t STEP = MOTECH_GPU_PREWARM_STEP_NS;
constexpr uint64_t BUDGET = MOTECH_GPU_PREWARM_BUDGET_NS;

static void test_batch(void) {
    static const struct {
        uint64_t step, took;
        uint32_t count, remaining, carried;
    } ROWS[] = {
        {STEP, 5 * MS, 3, 0, 0},       /* nothing remains */
        {STEP, 5 * MS, 0, 40, 1},      /* the first frame has no pace */
        {STEP, 0, 4, 40, 40},          /* a frame that took no time */
        {STEP, 4000 * MS, 1, 40, 1},   /* a state of seconds */
        {STEP, STEP, 1, 40, 1},        /* a state of exactly one step */
        {STEP, STEP / 2, 1, 40, 2},    /* and of half of one */
        {STEP, 20 * MS, 4, 40, 8},     /* four states in 20 ms */
        {STEP, MS, 1, 30, 30},         /* more fit than remain */
        {STEP, MS, 1, 1, 1},           /* the last one */
        {0, 1, 1, 84, 1},              /* a step of no time still moves */
        {STEP, UINT64_MAX, 1, 84, 1},  /* as does a frame without an end */
        {STEP, 1, UINT32_MAX, 84, 84}, /* the largest count */
        {UINT64_MAX, 1, 2, 84, 84},    /* a product past 64 bits does not wrap to a small one */
        {1016260, 2 * MS, 4, 40, 2},   /* the step of a display of 984 Hz */
        {27027027, 2 * MS, 4, 60, 54}, /* and of one of 37 Hz */
    };
    for (size_t i = 0; i < sizeof ROWS / sizeof ROWS[0]; i++) {
        CHECK_EQ(
            motech_gpu_prewarm_batch(ROWS[i].step, ROWS[i].took, ROWS[i].count, ROWS[i].remaining),
            ROWS[i].carried);
    }
}

/* The frames that 84 states take when each costs `each_ns`. */
static uint32_t frames_of(uint64_t each_ns) {
    uint32_t frames = 0;
    uint32_t count = 0;
    uint64_t took = 0;
    for (uint32_t left = 84; left > 0 && frames < 1000; left -= count) {
        count = motech_gpu_prewarm_batch(STEP, took, count, left);
        took = count * each_ns;
        frames++;
    }
    return frames;
}

static void test_whole_prewarm(void) {
    CHECK_EQ(frames_of(MS / 5), 2u);     /* a fast card: one state, then all the others */
    CHECK_EQ(frames_of(2000 * MS), 84u); /* a processor: the bar moves after every state */
}

static void test_budget(void) {
    CHECK(!motech_gpu_prewarm_spent(100 * MS, 100 * MS, BUDGET));
    CHECK(!motech_gpu_prewarm_spent(100 * MS + BUDGET - 1, 100 * MS, BUDGET));
    CHECK(motech_gpu_prewarm_spent(100 * MS + BUDGET, 100 * MS, BUDGET));
    CHECK(!motech_gpu_prewarm_spent(50 * MS, 100 * MS, BUDGET));
    CHECK(!motech_gpu_prewarm_spent(9, 10, 0));
    CHECK(motech_gpu_prewarm_spent(0, 0, 0));
    CHECK(motech_gpu_prewarm_spent(UINT64_MAX, 0, UINT64_MAX));
    CHECK(!motech_gpu_prewarm_spent(UINT64_MAX - 1, 0, UINT64_MAX));
    static_assert(MOTECH_GPU_PREWARM_WINDOW_NS < MOTECH_GPU_PREWARM_BUDGET_NS,
                  "a frame gives up on its window before the budget is gone");
}

int main(void) {
    test_begin();
    test_batch();
    test_whole_prewarm();
    test_budget();
    return test_finish();
}
