#ifndef MOTECH_CONFORMANCE_H
#define MOTECH_CONFORMANCE_H

#include <stdint.h>

#include "motech/audio.h"
#include "motech/engine.h"
#include "motech/net.h"
#include "motech/physics.h"
#include "motech/render.h"
#include "motech/scene.h"
#include "motech/status.h"

/**
 * @module Reusable E2E conformance and clean code checks that a GameMod links into its CTest suite.
 */

typedef void (*MoTechConformanceLogFn)(void *user, const char *line);

/**
 * Reusable E2E conformance and clean code checks. A GameMod links
 * motech_conformance into its own CTest suite, boots its engine and calls
 * motech_conformance_run_all. Each check records passes and failures in the
 * report. A check for a module that was not built counts as skipped.
 * @behavior Counts passed, failed and skipped checks and keeps the first failure text.
 * @invariant Every check function returns MOTECH_OK when the report has no failure.
 */
typedef struct MoTechConformance {
    uint32_t passed;
    uint32_t failed;
    uint32_t skipped;
    char first_failure[192];
    MoTechConformanceLogFn log; /* may be nullptr */
    void *log_user;
} MoTechConformance;

/**
 * Starts a report.
 * @behavior Zeroes the counters and sets the log callback.
 * @invariant The counters are 0 afterwards.
 */
void motech_conformance_init(MoTechConformance *report, MoTechConformanceLogFn log, void *user);

/**
 * Console demanded: built in commands, cvars, open and close, input capture, log and history.
 * @behavior Checks the console of the engine.
 * @invariant Returns MOTECH_OK when the report has no failure, or MOTECH_ERR_CONTRACT otherwise.
 */
int motech_conformance_console(MoTechConformance *report, MoTechEngine *engine);
/**
 * Booted GameMod with every callback, complete host table, deterministic fixed timestep ticks.
 * The mandatory callbacks include reseed.
 * @behavior Checks the boot and the GameMod contract of the engine.
 * @invariant Returns MOTECH_OK when the report has no failure, or MOTECH_ERR_CONTRACT otherwise.
 */
int motech_conformance_engine(MoTechConformance *report, MoTechEngine *engine);
/**
 * Layered base/ plus mods/ override. `scratch_dir` is an absolute path on `fs`,
 * it is created, filled and removed. run_all uses the engine's file system seam.
 * @behavior Checks pack layering on a scratch folder.
 * @invariant The scratch folder is removed when the check ends.
 */
int motech_conformance_pack(MoTechConformance *report, const MoTechFs *fs, const char *scratch_dir);
/**
 * Native input mapping, dead zone, clamp and rebind.
 * @behavior Checks the input map.
 * @invariant Returns MOTECH_OK when the report has no failure, or MOTECH_ERR_CONTRACT otherwise.
 */
int motech_conformance_input(MoTechConformance *report);
/**
 * 9 slice, HUD safe zone and anchors, transitions independent of the refresh rate.
 * @behavior Checks the UI math.
 * @invariant Returns MOTECH_OK when the report has no failure, or MOTECH_ERR_CONTRACT otherwise.
 */
int motech_conformance_ui(MoTechConformance *report);
/**
 * Physics plugin hook: complete table, impulse, raycast and deterministic stepping.
 * @behavior Checks a Physics plugin table.
 * @invariant Returns MOTECH_OK when the report has no failure, or MOTECH_ERR_CONTRACT otherwise.
 */
int motech_conformance_physics(MoTechConformance *report, const MoTechPhysicsApi *api);
/**
 * Network plugin hook: complete table, session lifecycle, peer connect/disconnect,
 * typed channel send/poll, stats and refused invalid input.
 * @behavior Checks a Network plugin table.
 * @invariant Returns MOTECH_OK when the report has no failure, or MOTECH_ERR_CONTRACT otherwise.
 */
int motech_conformance_net(MoTechConformance *report, const MoTechNetApi *api);

/**
 * Renderer plugin hook: complete table, frame rules, clear, quads, 9 slice,
 * triangles, camera, viewport clipping, blending, determinism and readback. It
 * probes pixels well inside shapes, so a GPU backend can pass too.
 * @behavior Checks a Renderer plugin table.
 * @invariant Pixels are probed well inside shapes, so a GPU backend can pass.
 */
int motech_conformance_render(MoTechConformance *report, const MoTechRendererApi *api);
/**
 * Scene plugin hook: complete table, the light evaluator for every light type,
 * scene rules, ambient, emission, point light falloff, shadow flags, determinism
 * and refused input. It probes pixels well inside shapes, so a GPU backend can
 * pass too.
 * @behavior Checks a Scene plugin table.
 * @invariant Pixels are probed well inside shapes, so a GPU backend can pass.
 */
int motech_conformance_scene(MoTechConformance *report, const MoTechSceneApi *api);
/**
 * Audio plugin hook: complete table, play, loop, stop, gain, voice ends and
 * invalid input. With `cvars` it also checks that s_volume and s_musicvolume
 * exist, are archived and scale the output. `cvars` may be nullptr.
 * @behavior Checks an Audio plugin table.
 * @invariant The volume cvars are checked only when `cvars` is set.
 */
int motech_conformance_audio(MoTechConformance *report, const MoTechAudioApi *api,
                             MoTechCvarRegistry *cvars);
/**
 * Config persistence on a booted engine: the commands writeconfig, bind, unbind,
 * unbindall, seta and exec, archived cvars and binds in the saved text, a load
 * that restores them, bound key dispatch and refused paths. The engine state is
 * restored when the check ends.
 * @behavior Checks config save and load on the engine.
 * @invariant The engine state is restored when the check ends.
 */
int motech_conformance_config(MoTechConformance *report, MoTechEngine *engine);

/**
 * Fixed step invariance on a booted engine: the engine is advanced at render cadences of 30, 60,
 * 144 and 240 hertz. The tick count follows the simulated time at every cadence, the fixed step
 * never changes, the alpha stays in 0 to 1 and drives the interpolation primitives exactly. A
 * cadence that would need more than four ticks per frame is left to the spiral guard.
 * @behavior Checks that the fixed step progression does not depend on the render cadence.
 * @invariant The fixed step of the engine is the same before and after the check.
 */
int motech_conformance_timing(MoTechConformance *report, MoTechEngine *engine);
/**
 * Viewport scaling on 4:3, 16:9, 21:9 and portrait surfaces: aspect derivation, orientation,
 * fitting, normalized layout round trips, safe insets and refusal of bad input.
 * @behavior Checks the viewport math on surfaces built from ratios, never from fixed pixel sizes.
 * @invariant Returns MOTECH_OK when the report has no failure, or MOTECH_ERR_CONTRACT otherwise.
 */
int motech_conformance_viewport(MoTechConformance *report);

/**
 * The random number contract without an engine: every known answer vector of motech/rng.h and
 * motech/shared_random.h, with floats compared by bit pattern, keyed draws in any order, refused
 * arguments that write and draw nothing, and a rollback that saves the record, runs 600 steps,
 * loads it and draws the same numbers again.
 * @behavior Checks the generator, the distribution helpers and the shared record.
 * @invariant Returns MOTECH_OK when the report has no failure, or MOTECH_ERR_CONTRACT otherwise.
 */
int motech_conformance_shared_random(MoTechConformance *report);
/**
 * The whole random number contract on a booted engine. Runs motech_conformance_shared_random, then
 * the seed of the engine: the cvar g_rngSeed with boot entropy at 0, refused seeds, a reset that
 * reaches the reseed hook of the game, and a second engine that refuses a GameMod without the hook
 * with MOTECH_ERR_CONTRACT. The game is reseeded from the original seed when the check ends.
 * @behavior Checks that the same seed reproduces the same draws and that no game ignores the seed.
 * @invariant The value of g_rngSeed is the same before and after the check. A null engine counts as
 * a failure.
 */
int motech_conformance_rng(MoTechConformance *report, MoTechEngine *engine);

/**
 * Runs everything. Physics, Renderer and Audio run when the engine holds that
 * plugin. Renderer and Audio fall back to the built in software reference, so
 * they never count as skipped. Scene always runs the software reference.
 * @behavior Runs every check in one report.
 * @invariant Renderer, Audio and Scene never count as skipped.
 */
int motech_conformance_run_all(MoTechConformance *report, MoTechEngine *engine,
                               const char *scratch_dir);

#endif
