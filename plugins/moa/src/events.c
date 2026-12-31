#include "internal.h"

#include <string.h>

/*
 * One call from outside opens the plugin and runs its handlers. While it is open, an event that a
 * command sends goes into the waiting list. After each handler the plugin starts what was attached
 * and empties the list, so no handler runs inside another.
 *
 * A command may attach and detach, so no place in the list of slots outlives a handler. A walk
 * keeps the entity and the serial of its last slot and looks up the next one.
 */

uint32_t motech_moa_slot_after(const MoTechMoa *moa, MoaEntity entity, uint64_t serial) {
    uint32_t low = 0;
    uint32_t high = moa->count;
    while (low < high) {
        const uint32_t middle = low + (high - low) / 2;
        const MoaSlot *slot = &moa->slots[middle];
        const bool later = slot->entity == entity && slot->serial > serial;
        if (slot->entity > entity || later) {
            high = middle;
        } else {
            low = middle + 1;
        }
    }
    return low;
}

/** Finds the slot of a behavior of an entity, of any module for a null unit. */
static MoaSlot *find_slot(const MoTechMoa *moa, MoaEntity entity, const char *behavior,
                          const MoaUnit *unit) {
    uint32_t at = motech_moa_slot_after(moa, entity, 0);
    for (; at < moa->count && moa->slots[at].entity == entity; at++) {
        const bool from_unit = unit == nullptr || moa->slots[at].unit == unit;
        if (from_unit && strcmp(moa->slots[at].behavior, behavior) == 0) {
            return &moa->slots[at];
        }
    }
    return nullptr;
}

/** Runs one handler of an instance. */
static void run_handler(MoTechMoa *moa, const MoaSlot *slot, const MoTechMoaEvent *event) {
    moa->source = slot->unit;
    const MoaOutcome outcome = moa_send(slot->instance, event->event, event->args, event->count);
    if (outcome.status == MOA_BAD_ARGUMENTS && !moa->refused) {
        moa->refused = true;
        motech_moa_log(moa, MOTECH_LOG_ERROR, "moa: the arguments of an event do not fit it");
    }
}

/** Sends the event start to an instance that did not have it. */
static void start(MoTechMoa *moa, MoaSlot *slot) {
    if (!slot->started) {
        const MoTechMoaEvent event = {.event = moa->start};
        slot->started = true;
        moa->unstarted--;
        run_handler(moa, slot, &event);
    }
}

/** Starts the first instance that waits for it. False when there is none. */
static bool start_next(MoTechMoa *moa) {
    if (moa->unstarted == 0) {
        return false;
    }
    uint32_t at = 0;
    while (moa->slots[at].started) {
        at++;
    }
    start(moa, &moa->slots[at]);
    return true;
}

/** Finds the next instance of a walk that was there when the walk began. */
static MoaSlot *next_target(const MoTechMoa *moa, const MoaSlot *last, MoaEntity only,
                            uint64_t end) {
    uint32_t at = motech_moa_slot_after(moa, last->entity, last->serial);
    while (at < moa->count && moa->slots[at].serial >= end) {
        at++;
    }
    if (at == moa->count) {
        return nullptr;
    }
    MoaSlot *slot = &moa->slots[at];
    return only == 0 || slot->entity == only ? slot : nullptr;
}

/** Runs the handlers of one waiting event. False when none waits. */
static bool send_next(MoTechMoa *moa) {
    if (moa->waiting_next == moa->waiting_count) {
        return false;
    }
    /* the list is never moved, and an entry stays until the call from outside ends */
    const MoaWaiting *waiting = &moa->waiting[moa->waiting_next++];
    const uint64_t end = moa->next_serial;
    MoaSlot last = {.entity = waiting->entity};
    MoaSlot *slot = next_target(moa, &last, waiting->entity, end);
    while (slot != nullptr) {
        last = *slot;
        run_handler(moa, slot, &waiting->event);
        while (start_next(moa)) {
        }
        slot = next_target(moa, &last, waiting->entity, end);
    }
    return true;
}

/** Starts and sends until nothing waits. The plugin is open. */
static void drain(MoTechMoa *moa) {
    while (start_next(moa) || send_next(moa)) {
    }
}

/** Opens the plugin for a call from outside. */
static void open_call(MoTechMoa *moa) {
    moa->active = true;
    moa->refused = false;
    moa->waiting_count = 0;
    moa->waiting_next = 0;
    moa_runtime_set_tick(moa->runtime, moa->config.host->tick(moa->config.host));
}

/** Starts what was attached outside a handler. */
static void settle(MoTechMoa *moa) {
    if (!moa->active) {
        open_call(moa);
        drain(moa);
        moa->active = false;
    }
}

/** Sends an event from outside, and after each handler what its commands caused. */
static int send_now(MoTechMoa *moa, MoaEntity entity, const MoTechMoaEvent *event) {
    open_call(moa);
    const uint64_t end = moa->next_serial;
    MoaSlot last = {.entity = entity};
    MoaSlot *slot = next_target(moa, &last, entity, end);
    while (slot != nullptr) {
        last = *slot;
        run_handler(moa, slot, event);
        drain(moa);
        slot = next_target(moa, &last, entity, end);
    }
    moa->active = false;
    return moa->refused ? MOTECH_ERR_INVALID : MOTECH_OK;
}

/** Keeps an event until the running handler ended. */
static int send_later(MoTechMoa *moa, MoaEntity entity, const MoTechMoaEvent *event) {
    if (moa->waiting_count == moa->config.max_events) {
        motech_moa_log(moa, MOTECH_LOG_ERROR, "moa: one call caused more events than max_events");
        return MOTECH_ERR_FULL;
    }
    moa->waiting[moa->waiting_count++] = (MoaWaiting){.entity = entity, .event = *event};
    return MOTECH_OK;
}

int motech_moa_send(MoTechMoa *moa, MoaEntity entity, const MoTechMoaEvent *event) {
    const bool given = moa != nullptr && event != nullptr;
    if (!given || event->event < 0 || event->count > MOTECH_MOA_ARGS_MAX) {
        return MOTECH_ERR_INVALID;
    }
    return moa->active ? send_later(moa, entity, event) : send_now(moa, entity, event);
}

int motech_moa_tick(MoTechMoa *moa) {
    if (moa == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    const MoTechTickRate rate = moa->config.host->tick_rate(moa->config.host);
    const double seconds =
        (double)rate.period_ns / ((double)rate.ticks * (double)MOTECH_NS_PER_SECOND);
    const MoTechMoaEvent event = {
        .event = moa->tick, .count = 1, .args = {moa_f32((float)seconds)}};
    return motech_moa_send(moa, 0, &event);
}

/** Finds a loaded module by its name. */
static const MoaUnit *find_unit(const MoTechMoa *moa, const char *name) {
    const MoaUnit *unit = moa->units;
    while (unit != nullptr && strcmp(unit->name, name) != 0) {
        unit = unit->next;
    }
    return unit;
}

/** Puts a new instance at its place in the list. */
static void insert(MoTechMoa *moa, const MoaSlot *slot) {
    const uint32_t at = motech_moa_slot_after(moa, slot->entity, slot->serial);
    memmove(&moa->slots[at + 1], &moa->slots[at], (moa->count - at) * sizeof *moa->slots);
    moa->slots[at] = *slot;
    moa->count++;
    moa->unstarted++;
}

int motech_moa_attach(MoTechMoa *moa, const char *module, const char *behavior, MoaEntity entity) {
    const bool named = moa != nullptr && module != nullptr && behavior != nullptr;
    MoaSlot slot = {.entity = entity};
    if (!named || entity == 0 || !motech_moa_name(slot.behavior, behavior, strlen(behavior))) {
        return MOTECH_ERR_INVALID;
    }
    slot.unit = find_unit(moa, module);
    if (slot.unit == nullptr) {
        return MOTECH_ERR_NOT_FOUND;
    }
    if (find_slot(moa, entity, slot.behavior, slot.unit) != nullptr) {
        return MOTECH_ERR_EXISTS;
    }
    if (moa->count == moa->config.max_instances) {
        return MOTECH_ERR_FULL;
    }
    slot.instance = moa_attach(slot.unit->module, slot.behavior, entity, nullptr);
    if (slot.instance == nullptr) {
        return MOTECH_ERR_NOT_FOUND;
    }
    slot.serial = moa->next_serial++;
    insert(moa, &slot);
    settle(moa);
    return MOTECH_OK;
}

int motech_moa_detach(MoTechMoa *moa, MoaEntity entity) {
    if (moa == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    const uint32_t from = motech_moa_slot_after(moa, entity, 0);
    uint32_t end = from;
    for (; end < moa->count && moa->slots[end].entity == entity; end++) {
        moa->unstarted -= moa->slots[end].started ? 0 : 1;
        moa_detach(moa->slots[end].instance);
    }
    memmove(&moa->slots[from], &moa->slots[end], (moa->count - end) * sizeof *moa->slots);
    moa->count -= end - from;
    const bool looped = motech_moa_loop_drop(moa, entity);
    return end > from || looped ? MOTECH_OK : MOTECH_ERR_NOT_FOUND;
}

int motech_moa_field(const MoTechMoa *moa, const MoTechMoaField *field, MoaValue *out) {
    if (moa == nullptr || field == nullptr || out == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    if (field->behavior == nullptr || field->name == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    const MoaSlot *slot = find_slot(moa, field->entity, field->behavior, nullptr);
    const bool found = slot != nullptr && moa_state_field(slot->instance, field->name, out);
    return found ? MOTECH_OK : MOTECH_ERR_NOT_FOUND;
}

uint32_t motech_moa_count(const MoTechMoa *moa) {
    return moa == nullptr ? 0 : moa->count;
}
