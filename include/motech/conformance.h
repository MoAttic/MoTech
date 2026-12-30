#ifndef MOTECH_CONFORMANCE_H
#define MOTECH_CONFORMANCE_H

#include <stdint.h>

#include "motech/animation.h"
#include "motech/audio.h"
#include "motech/engine.h"
#include "motech/gpu.h"
#include "motech/net.h"
#include "motech/participant.h"
#include "motech/physics.h"
#include "motech/render.h"
#include "motech/rollback.h"
#include "motech/scene.h"
#include "motech/session.h"
#include "motech/sim.h"
#include "motech/status.h"

/**
 * @module Reusable E2E conformance and clean code checks that a GameMod links into its CTest suite.
 * A GameMod MUST NOT skip a failing check.
 */

typedef void (*MoTechConformanceLogFn)(void *user, const char *line);

/* The bytes that the text of the first failure takes at most, its end included. */
constexpr size_t MOTECH_CONFORMANCE_FAILURE_BYTES = 192;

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
    char first_failure[MOTECH_CONFORMANCE_FAILURE_BYTES];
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
 * @invariant The scratch folder is removed when the check ends. A table with a missing call is a
 * failure and nothing is called through it.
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
 * Physics plugin hook: complete table, refused settings and bodies, impulse, raycast, overlap,
 * ragdolls and equal steps. With SAVE_STATE it also rolls back across a death, a removed body and
 * a changed mass, with LEVEL_MESH it drops a body on a floor and with POSE_DRIVE it pulls a joint
 * to a pose.
 * @behavior Checks a Physics plugin table in worlds of its own.
 * @invariant Returns MOTECH_OK when the report has no failure, or MOTECH_ERR_CONTRACT otherwise.
 */
int motech_conformance_physics(MoTechConformance *report, const MoTechPhysicsApi *api);
/**
 * Animation plugin hook: complete table, refused content, sampling between keys, blending with
 * joint weights and an additive layer, model matrices and results that do not depend on earlier
 * calls. With IK it also reaches a target with two bones and aims a joint.
 * @behavior Checks an Animation plugin table.
 * @invariant Returns MOTECH_OK when the report has no failure, or MOTECH_ERR_CONTRACT otherwise.
 */
int motech_conformance_animation(MoTechConformance *report, const MoTechAnimationApi *api);

/**
 * A GPU device under test.
 * @behavior Gives the table of the device and a callback that sets the output size of the next
 * shows.
 * @invariant The device holds no surface when a check starts and none of the check when it ends.
 */
typedef struct MoTechConformanceGpu {
    const MoTechGpuApi *api;
    int (*set_output)(void *user, int32_t width, int32_t height);
    void *user;
} MoTechConformanceGpu;
/**
 * The sizes of one GPU size check.
 * @behavior Holds the output and the target that is stretched over it.
 */
typedef struct MoTechConformanceGpuSize {
    int32_t output_width, output_height;
    int32_t target_width, target_height;
} MoTechConformanceGpuSize;
/**
 * GPU plugin hook: every blend, compare, wrap and texture function, depth in clip space, levels,
 * fog, masks, scissors, surfaces, refusals, shows with woven fields, an overlay and distance
 * field text, and pictures that stay within 8 of 255 of the software device in all but half a
 * percent of their pixels.
 * @behavior Checks a GPU device table.
 * @invariant Returns MOTECH_OK when the report has no failure, or MOTECH_ERR_CONTRACT otherwise.
 */
int motech_conformance_gpu(MoTechConformance *report, const MoTechConformanceGpu *stage);
/**
 * Shows one target on an output of a size and captures the four corners and the center.
 * @behavior Checks one pair of sizes.
 * @invariant A device whose output_side is too small passes only when it returns MOTECH_ERR_FULL.
 */
int motech_conformance_gpu_size(MoTechConformance *report, const MoTechConformanceGpu *stage,
                                const MoTechConformanceGpuSize *size);
/**
 * One second of lists and shows at two rates. Every list runs once and in order, a show has the
 * newest list and a repeated show gives equal pixels.
 * @behavior Checks `shows` shows over `lists` lists, which are at most 254.
 * @invariant Returns MOTECH_OK when the report has no failure, or MOTECH_ERR_CONTRACT otherwise.
 */
int motech_conformance_gpu_rate(MoTechConformance *report, const MoTechConformanceGpu *stage,
                                uint32_t shows, uint32_t lists);
/**
 * Network plugin hook on one endpoint: complete table, open and close, local address, clock, stats
 * and refused invalid input. The link checks need two endpoints and live in
 * motech_conformance_net_link.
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
 * scene rules, ambient, emission, point light falloff, shadow flags, determinism,
 * refused input and the limits that the table reports. It probes pixels well inside shapes, so a
 * GPU backend can pass too.
 * @behavior Checks a Scene plugin table.
 * @invariant Pixels are probed well inside shapes, so a GPU backend can pass.
 */
int motech_conformance_scene(MoTechConformance *report, const MoTechSceneApi *api);
/**
 * The lighting toggles of a Scene plugin, on a probe scene of its own: all combinations twice, one
 * color channel for each light source, every refused toggle and bake, and hidden meshes. It leaves
 * every toggle on and no geometry. motech_conformance_scene runs it.
 * @behavior Checks that every lighting toggle acts, stays apart from the others and repeats.
 * @invariant Returns MOTECH_OK when the report has no failure, or MOTECH_ERR_CONTRACT otherwise.
 */
int motech_conformance_lighting(MoTechConformance *report, const MoTechSceneApi *api);
/**
 * The lighting toggles at one frame size. The whole frame is allocated, so a large surface is best
 * checked as strips, such as its width by 2 and 2 by its height. It leaves every toggle on and no
 * geometry.
 * @behavior Checks every lighting toggle at the middle pixel of a width by height frame.
 * @invariant Returns MOTECH_ERR_INVALID and records nothing without a report, with an incomplete
 * table or with a side below 2 or above MOTECH_RENDER_MAX_DIMENSION.
 */
int motech_conformance_lighting_size(MoTechConformance *report, const MoTechSceneApi *api,
                                     uint32_t width, uint32_t height);
/**
 * Audio plugin hook: complete table, play, loop, stop, gain, voice ends and
 * invalid input. With `cvars` it also checks that the four volume cvars of
 * motech/audio.h exist, are archived and scale the output. `cvars` may be nullptr.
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
 * Runs everything, the short determinism proof included. The full proof is a test of its own, see
 * motech/conformance_proof.h. Physics, Animation, Renderer and Audio run when the engine holds that
 * plugin. Renderer and Audio fall back to the built in software reference, so
 * they never count as skipped. Scene always runs the software reference.
 * @behavior Runs every check in one report.
 * @invariant Renderer, Audio and Scene never count as skipped.
 */
int motech_conformance_run_all(MoTechConformance *report, MoTechEngine *engine,
                               const char *scratch_dir);

/**
 * The exact tick rate: valid bounds, equality across factors, tick start times without drift over
 * 2^40 ticks, the size prefix check and, on a booted engine, live rate changes.
 * @behavior Checks the tick rate and table functions and the rate of the engine.
 * @invariant The rate of the engine is the same before and after the check.
 */
int motech_conformance_tick_rate(MoTechConformance *report, MoTechEngine *engine);

/**
 * Two endpoints of one backend, ready to open.
 * @behavior Gives the host and client tables with their configs and the address the client joins. A
 * callback lets time pass. It waits for a socket backend and moves the clock of a loopback.
 * @invariant wrong_config differs from client_config by its passphrase only. It is nullptr for a
 * backend without encryption.
 */
typedef struct MoTechConformanceLink {
    const MoTechNetApi *host;
    const MoTechNetApi *client;
    const MoTechNetConfig *host_config;
    const MoTechNetConfig *client_config;
    const MoTechNetConfig *wrong_config;
    MoTechNetAddress address;
    void (*elapse)(void *user, uint64_t elapsed_ns);
    void *user;
} MoTechConformanceLink;

/**
 * Network plugin hook on two endpoints: connect, the promise of each channel, payload limits,
 * chunked messages of the full size, connectionless datagrams, end reasons and codes, receive
 * times, peer stats and a refused wrong passphrase.
 * @behavior Checks the link of a Network backend. An external backend runs it in its own suite.
 * @invariant Both endpoints are closed when the check ends.
 */
int motech_conformance_net_link(MoTechConformance *report, const MoTechConformanceLink *link);
/**
 * Participants: the canonical command bytes, refused bytes, repeats, tick widening, the view times
 * of actions, unique ids up to 64, swaps at a tick boundary, one fill per tick and the replay
 * controller.
 * @behavior Checks the participant module.
 * @invariant Returns MOTECH_OK when the report has no failure, or MOTECH_ERR_CONTRACT otherwise.
 */
int motech_conformance_participant(MoTechConformance *report);
/**
 * The simulation callbacks of a title for one tier. It runs `ticks` steps twice from one saved
 * state and compares every hash, state and shared random record. A tier without world save compares
 * the callbacks it has. The title calls it with its own tables and commands for its own CI.
 * @behavior Checks that a title can run a sync tier.
 * @invariant `cmds` holds `ticks` rows of MOTECH_PARTICIPANT_MAX commands. A world that can be
 * saved is the same before and after the check.
 */
int motech_conformance_sim(MoTechConformance *report, const MoTechSimOps *ops, uint32_t tier,
                           const MoTechMoveCmd *cmds, uint32_t ticks);

/**
 * A match that a bot of a title plays by itself.
 * @behavior Names the simulation, the BOT_AI controller that drives every participant, the mask of
 * participants and the length.
 * @invariant ops offers STEP_WORLD and WORLD_STATE. bot has the kind BOT_AI. participants is not 0
 * and ticks is at least 1.
 */
typedef struct MoTechConformanceControllers {
    const MoTechSimOps *ops;
    const MoTechController *bot;
    uint64_t participants;
    uint32_t ticks;
    uint32_t reserved;
} MoTechConformanceControllers;
/**
 * The uniform controller rule on the simulation of a title. The bot plays the match once and its
 * commands are recorded. A local human, a remote peer behind a lossy loopback session and a
 * recorded demo then give the same commands from the same saved state. A last pass deals all four
 * kinds over the participants and swaps each one halfway.
 * @behavior Checks that every pass gives the commands and the state hash of the first pass after
 * every tick. A failure names the pass, the first tick and the part that differ.
 * @invariant The world is the same before and after the check. A bot that changes the world past
 * its command fails.
 */
int motech_conformance_controllers(MoTechConformance *report,
                                   const MoTechConformanceControllers *match);
/**
 * The tick ring over a built in toy world: every tier, late and wrong commands, corrections, rewind
 * with its cap, restore, a refused authority draw in the move step and no allocation after
 * creation.
 * @behavior Checks the rollback module.
 * @invariant Returns MOTECH_OK when the report has no failure, or MOTECH_ERR_CONTRACT otherwise.
 */
int motech_conformance_rollback(MoTechConformance *report);
/**
 * The session over the loopback backend: joins, every refusal, the participant map, bots, a clock
 * that never falls, bundles, snapshots, a late join, the world log and malformed packets.
 * @behavior Checks the session module.
 * @invariant Returns MOTECH_OK when the report has no failure, or MOTECH_ERR_CONTRACT otherwise.
 */
int motech_conformance_session(MoTechConformance *report);

/**
 * The shape of one netplay soak.
 * @behavior Sets the tier, the rate, the length, the peers, the seats per peer, the bots and the
 * link faults.
 * @invariant peers times seats plus bots is at most MOTECH_PARTICIPANT_MAX.
 */
typedef struct MoTechConformanceSoak {
    MoTechTickRate tick_rate;
    MoTechNetLoopbackConfig link;
    uint32_t tier; /* MoTechSimTier */
    uint32_t ticks;
    uint32_t peers;
    uint32_t seats;
    uint32_t bots;
    uint32_t reserved;
} MoTechConformanceSoak;

/**
 * Plays a whole toy match over the loopback backend and measures it: equal hashes on every machine,
 * equal participant states after the last correction, no snapshot above one datagram and bytes per
 * peer below the limit.
 * @behavior Checks all three netplay layers together under one set of link faults.
 * @invariant Equal settings give equal results. No system clock and no socket is used.
 */
int motech_conformance_netplay(MoTechConformance *report, const MoTechConformanceSoak *soak);

#endif
