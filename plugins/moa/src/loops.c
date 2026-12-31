#include "internal.h"

#include <string.h>

/*
 * The sound cues that repeat. They are tick state and no events, so a rollback that takes back the
 * start of one takes back the cue too.
 */

/** The index of the first cue that does not come before an entity and a value. */
static uint32_t place_of(const MoTechMoa *moa, MoaEntity entity, uint32_t value) {
    uint32_t low = 0;
    uint32_t high = moa->loop_count;
    while (low < high) {
        const uint32_t middle = low + (high - low) / 2;
        const MoTechMoaLoop *loop = &moa->loops[middle];
        const bool earlier = loop->entity == entity && loop->value < value;
        if (loop->entity < entity || earlier) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }
    return low;
}

/** True when the cue at an index is that of an entity and a value. */
static bool is_at(const MoTechMoa *moa, uint32_t at, MoaEntity entity, uint32_t value) {
    return at < moa->loop_count && moa->loops[at].entity == entity && moa->loops[at].value == value;
}

/** Takes the cues from `from` up to `end` out of the list. */
static void cut(MoTechMoa *moa, uint32_t from, uint32_t end) {
    memmove(&moa->loops[from], &moa->loops[end], (moa->loop_count - end) * sizeof *moa->loops);
    moa->loop_count -= end - from;
}

bool motech_moa_loop_start(MoTechMoa *moa, MoaEntity entity, uint32_t value) {
    const uint32_t at = place_of(moa, entity, value);
    if (is_at(moa, at, entity, value)) {
        return true;
    }
    if (moa->loop_count == moa->config.max_loops) {
        return false;
    }
    memmove(&moa->loops[at + 1], &moa->loops[at], (moa->loop_count - at) * sizeof *moa->loops);
    moa->loops[at] = (MoTechMoaLoop){.entity = entity, .value = value};
    moa->loop_count++;
    return true;
}

void motech_moa_loop_stop(MoTechMoa *moa, MoaEntity entity, uint32_t value) {
    const uint32_t at = place_of(moa, entity, value);
    if (is_at(moa, at, entity, value)) {
        cut(moa, at, at + 1);
    }
}

bool motech_moa_loop_drop(MoTechMoa *moa, MoaEntity entity) {
    const uint32_t from = place_of(moa, entity, 0);
    uint32_t end = from;
    while (end < moa->loop_count && moa->loops[end].entity == entity) {
        end++;
    }
    cut(moa, from, end);
    return end > from;
}

const MoTechMoaLoop *motech_moa_loops(const MoTechMoa *moa, uint32_t *count) {
    if (count == nullptr) {
        return nullptr;
    }
    *count = moa == nullptr ? 0 : moa->loop_count;
    return moa == nullptr ? nullptr : moa->loops;
}
