#ifndef MOTECH_DEATH_HANDOFF_H
#define MOTECH_DEATH_HANDOFF_H

#include <stddef.h>
#include <stdint.h>

#include "motech/safety.h"
#include "motech/step.h"

/**
 * @module The handoff of a body from its death clip to its ragdoll: the release mark that a game
 * gives a clip, the time of the handoff and what poses the body in each tick of a death. Up to its
 * mark the body follows its clip, on the ground and through the air. A clip is a number of the
 * game. The marks are content and no part of the tick state. An API that returns an int returns a
 * negative status on failure and then writes nothing.
 */

/* The release of a clip without a mark, in seconds. The owner set it for every game. */
#define MOTECH_DEATH_RELEASE_SECONDS 0.4

/**
 * The release mark of one death clip.
 * @behavior Names a clip and the seconds after the death at which the body leaves it.
 * @invariant release_seconds is finite, from 0 to MOTECH_PHYSICS_SECONDS_MOST. 0 releases the
 * body in the tick of the death.
 */
typedef struct MoTechDeathMark {
    uint32_t clip;
    double release_seconds;
} MoTechDeathMark;

/**
 * The marks of the death clips of one game.
 * @behavior Lists the clips that have a mark. A clip that is not listed has none.
 * @invariant The clips rise strictly, so no clip has two marks. marks is null only when mark_count
 * is 0, which is a game without any mark. The array belongs to the game and outlives the profile.
 */
typedef struct MoTechDeathProfile {
    const MoTechDeathMark *marks MOTECH_COUNTED_BY(mark_count);
    size_t mark_count;
} MoTechDeathProfile;

/**
 * What poses a dying body in one tick.
 * @behavior Names the three stages of a death in their order.
 * @invariant 0 is not a stage, so a value that was never written is none.
 */
typedef enum MoTechDeathStage {
    MOTECH_DEATH_CLIP = 1, /* the clip poses the body and no ragdoll moves it */
    MOTECH_DEATH_RELEASE,  /* the one tick in which the game makes the ragdoll */
    MOTECH_DEATH_RAGDOLL   /* the ragdoll has the body */
} MoTechDeathStage;

/**
 * Checks the marks of a game.
 * @behavior Returns MOTECH_OK for a profile that holds to its invariant.
 * @invariant Returns MOTECH_ERR_INVALID otherwise. A game calls it as it loads its content.
 */
[[nodiscard]] int motech_death_profile_check(const MoTechDeathProfile *profile);

/**
 * The seconds after a death at which the body leaves a clip.
 * @behavior Writes the mark of the clip, or MOTECH_DEATH_RELEASE_SECONDS when it has none.
 * @invariant Returns MOTECH_ERR_INVALID on a bad profile or a null output.
 */
[[nodiscard]] int motech_death_release_seconds(const MoTechDeathProfile *profile, uint32_t clip,
                                               double *seconds);

/**
 * The same time in ticks of a rate.
 * @behavior Writes 0 for a mark of 0 seconds. Any other time gives the ticks of
 * motech_physics_seconds_to_ticks, at least 1.
 * @invariant Returns MOTECH_ERR_INVALID on a bad profile, a rate that motech_tick_rate_valid
 * refuses or a null output.
 */
[[nodiscard]] int motech_death_release_ticks(const MoTechDeathProfile *profile, uint32_t clip,
                                             MoTechTickRate rate, uint32_t *ticks);

/**
 * The stage of a death, dead_ticks ticks after the tick of the death.
 * @behavior Writes MOTECH_DEATH_CLIP below the ticks of motech_death_release_ticks: the body stands
 * where its clip has it, on the ground or in the air. Writes MOTECH_DEATH_RELEASE at that count:
 * the game calls motech_ragdoll_enter with the poses of the clip in the tick before and in this
 * one, so the ragdoll starts at the place and with the speed of the clip. Writes
 * MOTECH_DEATH_RAGDOLL above it.
 * @invariant The marks, the clip, the rate and dead_ticks alone decide, so a body in the air is not
 * released before its mark. A game that lets go earlier for a cause of its own, such as a hit, asks
 * no more for that death. Returns MOTECH_ERR_INVALID as motech_death_release_ticks does.
 */
[[nodiscard]] int motech_death_stage(const MoTechDeathProfile *profile, uint32_t clip,
                                     MoTechTickRate rate, uint32_t dead_ticks,
                                     MoTechDeathStage *stage);

#endif
