#ifndef MOTECH_PHYSICS_STATE_H
#define MOTECH_PHYSICS_STATE_H

#include <stddef.h>

#include "motech/physics.h"
#include "motech/state.h"
#include "motech/status.h"

/**
 * @module A physics world as one part of the tick state. A GameMod MUST list the part of every
 * world that a tick steps.
 */

/**
 * The world behind a part.
 * @behavior Names the plugin table, the world and the largest saved state of its config.
 * @invariant It outlives the part. A game that opens another world writes it here.
 */
typedef struct MoTechPhysicsState {
    const MoTechPhysicsApi *api;
    MoTechPhysicsWorld *world;
    size_t state_bytes; /* that of the config of the world */
} MoTechPhysicsState;

/**
 * Makes the part "physics" of a world.
 * @behavior Fills a part that goes through state_save, state_restore and state_hash of the plugin.
 * @invariant Returns MOTECH_ERR_INVALID on a null argument, a size of 0 or one past
 * MOTECH_STATE_PART_MAX_BYTES and MOTECH_ERR_UNSUPPORTED for a plugin without SAVE_STATE.
 */
[[nodiscard]] int motech_physics_state_part(MoTechPhysicsState *state, MoTechStatePart *out);

#endif
