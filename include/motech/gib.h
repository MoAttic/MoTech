#ifndef MOTECH_GIB_H
#define MOTECH_GIB_H

#include <stddef.h>
#include <stdint.h>

#include "motech/physics.h"
#include "motech/safety.h"
#include "motech/status.h"
#include "motech/vec3.h"

/**
 * @module Gibs: thrown debris as FREE bodies of any Physics plugin. A game steps the world, reads
 * each gib with body_state and culls the ones that left the level or fell asleep. The list of gib
 * ids is state of the game, so a game that rolls back MUST keep it in its tick state.
 */

/**
 * When a gib goes away.
 * @behavior A gib goes when its center leaves the box from low to high, or when it sleeps and
 * cull_resting is 1.
 * @invariant low is below high on every axis and cull_resting is 0 or 1. No field has a default.
 */
typedef struct MoTechGibLimits {
    MoTechVec3 low;
    MoTechVec3 high;
    uint32_t cull_resting;
} MoTechGibLimits;

/**
 * How one gib starts.
 * @behavior Holds the body and the push that throws it, at a world point, or at the center of the
 * body for a null point.
 * @invariant The body is FREE and the impulse and the point are finite.
 */
typedef struct MoTechGibThrow {
    MoTechBodyDesc body;
    MoTechVec3 impulse;
    MOTECH_NULLABLE(const MoTechVec3 *) point;
} MoTechGibThrow;

/**
 * Throws one gib.
 * @behavior Creates the body, pushes it and writes its id.
 * @invariant Returns MOTECH_ERR_INVALID on a null argument or a throw that breaks its invariant,
 * the refusals of motech_physics_api_check and motech_body_validate, and those of the plugin. A
 * refused call leaves no body behind.
 */
[[nodiscard]] int motech_gib_spawn(const MoTechPhysicsApi *api, MoTechPhysicsWorld *world,
                                   const MoTechGibThrow *thrown, MoTechBodyId *out);
/**
 * Removes the gibs that are done.
 * @behavior Destroys every listed body that the limits end and closes the gaps of the list in
 * order. Writes the new count.
 * @invariant Returns MOTECH_ERR_INVALID on a null argument or bad limits and the refusals of
 * motech_physics_api_check before it touches anything. A refusal of the plugin for one id stops the
 * call. The list then holds every id whose body it did not destroy.
 */
[[nodiscard]] int motech_gib_cull(const MoTechPhysicsApi *api, MoTechPhysicsWorld *world,
                                  const MoTechGibLimits *limits, MoTechBodyId *gibs, size_t *count);

#endif
