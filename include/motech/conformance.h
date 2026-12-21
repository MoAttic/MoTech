#ifndef MOTECH_CONFORMANCE_H
#define MOTECH_CONFORMANCE_H

#include <stdint.h>

#include "motech/engine.h"
#include "motech/physics.h"
#include "motech/status.h"

/*
 * Reusable E2E conformance and clean code checks. A GameMod links
 * motech_conformance into its own CTest suite, boots its engine and calls
 * motech_conformance_run_all. Each check records passes and failures in the
 * report. A check for a module that was not built counts as skipped.
 *
 * Every function returns MOTECH_OK when the report has no failure, or
 * MOTECH_ERR_CONTRACT otherwise.
 */
typedef void (*MoTechConformanceLogFn)(void *user, const char *line);

typedef struct MoTechConformance {
    uint32_t passed;
    uint32_t failed;
    uint32_t skipped;
    char first_failure[192];
    MoTechConformanceLogFn log; /* may be nullptr */
    void *log_user;
} MoTechConformance;

void motech_conformance_init(MoTechConformance *report, MoTechConformanceLogFn log, void *user);

/* Console demanded: built in commands, cvars, open and close, input capture, log and history. */
int motech_conformance_console(MoTechConformance *report, MoTechEngine *engine);
/* Booted GameMod with every callback, complete host table, deterministic fixed timestep ticks. */
int motech_conformance_engine(MoTechConformance *report, MoTechEngine *engine);
/* Layered base/ plus mods/ override. `scratch_dir` is created, filled and removed. */
int motech_conformance_pack(MoTechConformance *report, const char *scratch_dir);
/* Native input mapping, dead zone, clamp and rebind. */
int motech_conformance_input(MoTechConformance *report);
/* 9 slice, HUD safe zone and anchors, transitions independent of the refresh rate. */
int motech_conformance_ui(MoTechConformance *report);
/* Physics plugin hook: complete table, impulse, raycast and deterministic stepping. */
int motech_conformance_physics(MoTechConformance *report, const MoTechPhysicsApi *api);

/* Runs everything. Physics runs when the engine holds a Physics plugin. */
int motech_conformance_run_all(MoTechConformance *report, MoTechEngine *engine,
                               const char *scratch_dir);

#endif
