#ifndef MOTECH_TEST_STATELESS_H
#define MOTECH_TEST_STATELESS_H

#include "check.h"
#include "motech/engine.h"

/* Callbacks for a GameMod of a test that declares no tick state and hears no event. */

static inline int no_state(void *, MoTechStateSet *out) {
    *out = (MoTechStateSet){0};
    return MOTECH_OK;
}

static inline void no_event(void *, const MoTechTickEvent *) {
}

/* Runs one tick, so the changes that wait for it apply, and keeps the engine running. */
static inline void settle(MoTechEngine *engine) {
    CHECK_EQ(motech_engine_step(engine), MOTECH_OK);
    motech_engine_set_paused(engine, false);
}

#endif
