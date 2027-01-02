#include "motech/gpu_prewarm.h"

uint32_t motech_gpu_prewarm_batch(uint64_t step_ns, uint64_t took_ns, uint32_t count,
                                  uint32_t remaining) {
    if (remaining == 0) {
        return 0;
    }
    if (count == 0) {
        return 1;
    }
    if (took_ns == 0) {
        return remaining;
    }
    /* A step past this many nanoseconds for each state would wrap the product. */
    const uint64_t most = UINT64_MAX / count;
    const uint64_t fit = (step_ns < most ? step_ns : most) * count / took_ns;
    if (fit < 1) {
        return 1;
    }
    return fit < remaining ? (uint32_t)fit : remaining;
}

bool motech_gpu_prewarm_spent(uint64_t now_ns, uint64_t start_ns, uint64_t budget_ns) {
    return now_ns >= start_ns && now_ns - start_ns >= budget_ns;
}
