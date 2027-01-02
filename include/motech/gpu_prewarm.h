#ifndef MOTECH_GPU_PREWARM_H
#define MOTECH_GPU_PREWARM_H

#include <stdint.h>

/**
 * @module The pace of a pipeline prewarm, which draws each state of a game once behind a loading
 * bar. A driver compiles on the first draw of a state, for seconds where the processor draws, so a
 * frame of the bar for every state costs more than the states do. Each frame carries as many states
 * as fit in one step of the bar. A fast machine is done in a few frames and a slow one still moves
 * the bar. It knows no clock and no device. Every time is in nanoseconds.
 */

/* The time that one frame of the bar should take. */
constexpr uint64_t MOTECH_GPU_PREWARM_STEP_NS = 40000000;
/* The time after which a prewarm starts no more of the states that a game can do without. */
constexpr uint64_t MOTECH_GPU_PREWARM_BUDGET_NS = 4000000000;
/* The time that a frame may wait until the window has an image to draw into. */
constexpr uint64_t MOTECH_GPU_PREWARM_WINDOW_NS = 2000000000;

/**
 * Counts the states that the next frame carries.
 * @behavior Returns as many as fit in `step_ns` at the pace of the last frame, which drew `count`
 * states in `took_ns`. The first frame has no pace, which a count of 0 says, and carries one. After
 * a frame that took no time the next one carries all that remain.
 * @invariant At least 1 and at most `remaining`, and 0 when none remains.
 */
[[nodiscard]] uint32_t motech_gpu_prewarm_batch(uint64_t step_ns, uint64_t took_ns, uint32_t count,
                                                uint32_t remaining);
/**
 * Tells whether a budget is spent.
 * @behavior Returns true once `now_ns` is `budget_ns` or more past `start_ns`.
 * @invariant A clock that went back has spent nothing.
 */
[[nodiscard]] bool motech_gpu_prewarm_spent(uint64_t now_ns, uint64_t start_ns, uint64_t budget_ns);

#endif
