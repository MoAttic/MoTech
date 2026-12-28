#ifndef MOTECH_DEATH_HANDOFF_H
#define MOTECH_DEATH_HANDOFF_H

#include <stddef.h>
#include <stdint.h>

#include "motech/safety.h"
#include "motech/step.h"

/**
 * @module The handoff of a body from its death clip to its ragdoll: the release mark that a game
 * gives a clip and the time of the handoff. A clip is a number of the game. The marks are content
 * and no part of the tick state. An API that returns an int returns a negative status on failure
 * and then writes nothing.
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

#endif
