#ifndef MOTECH_CONFORMANCE_PROOF_H
#define MOTECH_CONFORMANCE_PROOF_H

#include <stdint.h>

#include "motech/animation.h"
#include "motech/conformance.h"
#include "motech/engine.h"
#include "motech/physics.h"
#include "motech/state.h"
#include "motech/tick.h"

/**
 * @module The determinism proof. It runs a GameMod several times, compares the state hash after
 * every tick and names the first tick and the part that differ. A GameMod MUST pass
 * motech_conformance_proof in its own CI on every platform it ships on.
 */

/* The length of a full proof. A unit test runs a shorter one. */
#define MOTECH_PROOF_TICKS_USUAL 3000u
/* The largest name of a pass in bytes, with its end. */
#define MOTECH_PROOF_PASS_BYTES 32u

/**
 * What a proof runs.
 * @behavior Sets the length, the depth of each rollback, the thread count of the last passes and
 * the callbacks. open creates an engine with every plugin and the GameMod registered, and a physics
 * world that will step on `threads` threads. inputs writes the inputs of a tick and returns their
 * count.
 * @invariant open never boots the engine, because the proof pins the seed first. inputs gives equal
 * inputs for equal ticks. ticks is a multiple of back, back is at least 1 and threads at least 2.
 */
typedef struct MoTechConformanceProof {
    MoTechTableHeader table;
    uint32_t ticks;
    uint32_t back;
    uint32_t threads;
    uint32_t reserved;
    uint64_t seed; /* not 0 */
    int (*open)(void *user, uint32_t threads, MoTechEngine **out);
    void (*close)(void *user, MoTechEngine *engine);
    size_t (*inputs)(void *user, uint64_t tick, MoTechTickInput *out, size_t capacity);
    void *user;
} MoTechConformanceProof;

/**
 * What a proof found.
 * @behavior Holds the hash after the last tick. After a failure it names the pass, the first tick
 * that differs and the part that differs.
 * @invariant pass and part are empty when every pass agrees. The hash is equal on every platform
 * for a game whose plugins give equal bits.
 */
typedef struct MoTechProofResult {
    uint64_t hash;
    uint64_t tick;
    char pass[MOTECH_PROOF_PASS_BYTES];
    char part[MOTECH_STATE_NAME_BYTES];
} MoTechProofResult;

/**
 * Proves that a GameMod is deterministic.
 * @behavior Runs the GameMod twice from the seed, then with a wrong guess, a rollback and two
 * reruns in every `back` ticks, then from a state that another engine saved, then straight and with
 * rollbacks on `threads` threads. Every tick of every pass gives the hash of the first pass.
 * @invariant Returns MOTECH_OK when the report has no failure, or MOTECH_ERR_CONTRACT otherwise.
 * The proof ends at the first tick that differs. `result` may be nullptr.
 */
int motech_conformance_proof(MoTechConformance *report, const MoTechConformanceProof *proof,
                             MoTechProofResult *result);
/**
 * The short proof on an engine that is already booted, which motech_conformance_run_all runs.
 * @behavior Runs some ticks twice from one saved state, checks that a render and a pause change
 * nothing and that a step runs one tick.
 * @invariant The tick state and the pause are the same before and after the check.
 */
int motech_conformance_determinism(MoTechConformance *report, MoTechEngine *engine);

/**
 * The plugins under a reference proof.
 * @behavior Names a Physics table, an Animation table or both, and the shape of the proof.
 * @invariant At least one table is set. The Physics plugin offers SAVE_STATE.
 */
typedef struct MoTechReferenceProof {
    const MoTechPhysicsApi *physics;
    const MoTechAnimationApi *animation;
    uint32_t ticks;
    uint32_t back;
    uint32_t threads;
} MoTechReferenceProof;
/**
 * Runs the proof with the built in reference GameMod over the plugins.
 * @behavior The game creates and removes bodies and ragdolls, changes their mask and matter, drives
 * joints, samples a clip and takes keys, commands and cvars as inputs.
 * @invariant The refusals and the result are those of motech_conformance_proof. A named table
 * that fails its api check is a failure with MOTECH_ERR_CONTRACT, and nothing is called through it.
 */
int motech_conformance_reference_proof(MoTechConformance *report,
                                       const MoTechReferenceProof *reference,
                                       MoTechProofResult *result);

#endif
