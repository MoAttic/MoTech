#include "internal.h"

/**
 * @module The rewind of lag compensation over the pose ring. A step MUST restore its rewind before
 * it ends.
 */

/** Nanoseconds in one microsecond. */
constexpr uint64_t NS_PER_US = 1000;

/** The blend of two ring poses that a rewind shows. */
typedef struct LagTarget {
    uint64_t older;
    uint64_t newer;
    uint32_t fraction;
} LagTarget;

/** Finds the pose of a participant at a tick, or gives nullptr. */
static const uint8_t *pose_find(const MoTechRollback *rollback, uint64_t tick,
                                uint32_t participant) {
    size_t index = (size_t)(tick % (rollback->lag_ticks + 1u));
    if (rollback->pose_tick[index] != tick ||
        (rollback->pose_mask[index] & motech_rollback_bit(participant)) == 0) {
        return nullptr;
    }
    size_t offset = index * MOTECH_PARTICIPANT_MAX + participant;
    return rollback->poses + offset * rollback->pose_stride;
}

int motech_lag_capture(MoTechRollback *rollback, const MoTechRollbackSlot *slot) {
    size_t index = (size_t)(slot->tick % (rollback->lag_ticks + 1u));
    rollback->pose_tick[index] = slot->tick;
    rollback->pose_mask[index] = 0;
    for (uint32_t p = 0; p < MOTECH_PARTICIPANT_MAX; p++) {
        /* one that left during the step leaves no pose for the next holder of its id */
        if ((slot->active & rollback->active & motech_rollback_bit(p)) == 0) {
            continue;
        }
        size_t offset = index * MOTECH_PARTICIPANT_MAX + p;
        int rc = rollback->lag.capture(rollback->lag.self, (MoTechParticipantId)p,
                                       rollback->poses + offset * rollback->pose_stride);
        if (rc != MOTECH_OK) {
            return rc;
        }
        rollback->pose_mask[index] |= motech_rollback_bit(p);
    }
    return MOTECH_OK;
}

/** Gives the longest rewind that the cap and the ring allow, in tick fractions. */
static uint64_t lag_window(const MoTechRollback *rollback) {
    uint64_t cap_ns = (uint64_t)rollback->lag_cap_us * NS_PER_US;
    uint64_t cap =
        cap_ns * rollback->tick_rate.ticks * MOTECH_TICK_FRACTIONS / rollback->tick_rate.period_ns;
    uint64_t ring = (uint64_t)rollback->lag_ticks * MOTECH_TICK_FRACTIONS;
    return cap < ring ? cap : ring;
}

/** Measures how far a view lies behind the present, in tick fractions up to one past `limit`. */
static uint64_t view_age(const MoTechTickTime *view, uint64_t present, uint64_t limit) {
    if (view->tick > present) {
        return 0;
    }
    uint64_t ticks = present - view->tick;
    if (ticks > limit / MOTECH_TICK_FRACTIONS + 1u) {
        return limit + 1u;
    }
    uint64_t fractions = ticks * MOTECH_TICK_FRACTIONS;
    return fractions > view->fraction ? fractions - view->fraction : 0;
}

/** Limits a view to what the ring may show and names the two poses around it. */
static LagTarget lag_target(MoTechRollback *rollback, const MoTechTickTime *view) {
    uint64_t present = rollback->next > rollback->start ? rollback->next - 1u : rollback->start;
    uint64_t window = lag_window(rollback);
    uint64_t age = view_age(view, present, window);
    if (age > window) {
        age = window;
        rollback->stats.capped_rewinds++;
    }
    uint64_t captured = (present - rollback->start) * MOTECH_TICK_FRACTIONS;
    if (age > captured) {
        age = captured;
    }
    LagTarget target;
    target.fraction =
        (uint32_t)((MOTECH_TICK_FRACTIONS - age % MOTECH_TICK_FRACTIONS) % MOTECH_TICK_FRACTIONS);
    target.older = present - (age + MOTECH_TICK_FRACTIONS - 1u) / MOTECH_TICK_FRACTIONS;
    target.newer = target.older + (target.fraction != 0 ? 1u : 0u);
    return target;
}

/** Shifts one participant, or leaves it in place when a pose is missing. */
static int shift_one(MoTechRollback *rollback, uint32_t participant, const LagTarget *target) {
    const uint8_t *older = pose_find(rollback, target->older, participant);
    const uint8_t *newer = pose_find(rollback, target->newer, participant);
    if (older == nullptr || newer == nullptr) {
        return MOTECH_OK;
    }
    uint8_t *present = rollback->present + participant * rollback->pose_stride;
    MoTechParticipantId id = (MoTechParticipantId)participant;
    int rc = rollback->lag.capture(rollback->lag.self, id, present);
    if (rc != MOTECH_OK) {
        return rc;
    }
    rollback->shifted |= motech_rollback_bit(participant);
    return rollback->lag.shift(rollback->lag.self, id, older, newer, target->fraction);
}

/** Shifts every live participant other than the actor and undoes all on a failure. */
static int shift_all(MoTechRollback *rollback, uint32_t actor, const LagTarget *target) {
    uint64_t targets = rollback->active & ~motech_rollback_bit(actor);
    for (uint32_t p = 0; p < MOTECH_PARTICIPANT_MAX; p++) {
        if ((targets & motech_rollback_bit(p)) == 0) {
            continue;
        }
        int rc = shift_one(rollback, p, target);
        if (rc != MOTECH_OK) {
            int undo = motech_lag_restore_all(rollback);
            return undo != MOTECH_OK ? undo : rc;
        }
    }
    return MOTECH_OK;
}

int motech_rollback_rewind(MoTechRollback *rollback, MoTechParticipantId actor,
                           const MoTechTickTime *view, MoTechTickTime *used) {
    bool unset = rollback == nullptr || view == nullptr || used == nullptr;
    if (unset || !rollback->live) {
        return MOTECH_ERR_INVALID;
    }
    if (!rollback->has_lag) {
        return MOTECH_ERR_UNSUPPORTED;
    }
    bool misviewed = view->fraction >= MOTECH_TICK_FRACTIONS || view->reserved != 0;
    if (!rollback->in_step || actor >= MOTECH_PARTICIPANT_MAX || misviewed) {
        return MOTECH_ERR_INVALID;
    }
    if (rollback->rewound) {
        return MOTECH_ERR_EXISTS;
    }
    LagTarget target = lag_target(rollback, view);
    rollback->rewound = true;
    int rc = shift_all(rollback, actor, &target);
    if (rc != MOTECH_OK) {
        return rc;
    }
    *used = (MoTechTickTime){.tick = target.older, .fraction = target.fraction};
    return MOTECH_OK;
}

int motech_lag_restore_all(MoTechRollback *rollback) {
    int result = MOTECH_OK;
    for (uint32_t p = MOTECH_PARTICIPANT_MAX; p-- > 0;) {
        if ((rollback->shifted & motech_rollback_bit(p)) == 0) {
            continue;
        }
        int rc = rollback->lag.restore(rollback->lag.self, (MoTechParticipantId)p,
                                       rollback->present + p * rollback->pose_stride);
        if (result == MOTECH_OK) {
            result = rc;
        }
    }
    rollback->shifted = 0;
    rollback->rewound = false;
    return result;
}

int motech_rollback_restore(MoTechRollback *rollback) {
    if (rollback == nullptr || !rollback->live || !rollback->rewound) {
        return MOTECH_ERR_INVALID;
    }
    return motech_lag_restore_all(rollback);
}
