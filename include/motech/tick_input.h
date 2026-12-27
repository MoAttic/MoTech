#ifndef MOTECH_TICK_INPUT_H
#define MOTECH_TICK_INPUT_H

#include <stdint.h>

#include "motech/plugin.h"
#include "motech/status.h"

/**
 * @module The tick input commit: the poll thread records button levels at its own rate and the
 * simulation thread commits one snapshot per tick. A simulation MUST read its buttons from that
 * snapshot alone. No call waits for a lock.
 */

/* The buttons of one accumulator. Button n is bit n of every mask. */
#define MOTECH_TICK_BUTTONS_MAX 64u
/* The most presses and releases that wait for one commit. */
#define MOTECH_TICK_EDGES_MAX 1024u

/**
 * The buttons of one simulation tick.
 * @behavior A window runs from one commit to the next. pressed_in_window and released_in_window
 * hold every button that went down or up in it, held_now every button that is down at the commit
 * and active_in_window every button of held_now or pressed_in_window. So a click shorter than a
 * tick is in pressed_in_window and active_in_window of one tick and in neither of the next.
 * @invariant A plain copy that no later call changes. tick counts the commits from 0 and fixed_dt
 * is the length of the tick in seconds. A button has one press in a window however often it went
 * down in it.
 */
typedef struct MoTechTickInput {
    uint64_t tick;
    double fixed_dt;
    uint64_t pressed_in_window;
    uint64_t released_in_window;
    uint64_t held_now;
    uint64_t active_in_window;
} MoTechTickInput;

/**
 * The presses and releases that wait for the next commit, for the buttons of one player.
 * @behavior Carries them from one poll thread to one simulation thread.
 * @invariant Exactly one thread records and exactly one thread commits. They may be the same one.
 */
typedef struct MoTechTickAccumulator MoTechTickAccumulator;

/**
 * Makes an accumulator.
 * @behavior Returns an accumulator with every button up and tick 0 next, or null without memory.
 * @invariant The caller frees it with motech_tick_input_destroy.
 */
[[nodiscard]] MoTechTickAccumulator *motech_tick_input_create(void);

/**
 * Frees an accumulator.
 * @behavior Releases its memory. A null accumulator is ignored.
 * @invariant No thread may use it during or after this call.
 */
void motech_tick_input_destroy(MoTechTickAccumulator *accumulator);

/**
 * Records the level of a button, on the poll thread.
 * @behavior A level other than the one recorded last is a press or a release of the running
 * window. The same level again adds nothing, so a poll loop records every button on every poll and
 * an event loop records every event as it arrives.
 * @invariant Returns MOTECH_ERR_INVALID for a null accumulator or a button of
 * MOTECH_TICK_BUTTONS_MAX or more. Returns MOTECH_ERR_FULL when MOTECH_TICK_EDGES_MAX edges wait.
 * A refused call records nothing and keeps the level, so a later call can record it.
 */
[[nodiscard]] int motech_tick_input_record(MoTechTickAccumulator *accumulator, uint32_t button,
                                           bool down);

/**
 * Commits the window as the input of the next tick, on the simulation thread.
 * @behavior Writes the snapshot of every edge recorded before this call and not yet committed, then
 * starts the next window with the held buttons kept. The rate gives fixed_dt, so a rate change
 * applies from the commit that names it and tick counts on.
 * @invariant Returns MOTECH_ERR_INVALID and changes nothing on a null argument or a rate that
 * motech_tick_rate_valid refuses. A game commits exactly once per simulation tick. A rollback or a
 * replay reuses the stored snapshot and never commits again.
 */
[[nodiscard]] int motech_tick_input_commit(MoTechTickAccumulator *accumulator, MoTechTickRate rate,
                                           MoTechTickInput *out);

#endif
