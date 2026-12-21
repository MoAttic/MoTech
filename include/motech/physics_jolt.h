#ifndef MOTECH_PHYSICS_JOLT_H
#define MOTECH_PHYSICS_JOLT_H

#include "motech/physics.h"

/**
 * @module Entry points of the optional Jolt physics plugin.
 */

/**
 * One Jolt physics world.
 * @behavior Owns up to 4096 live bodies and every ragdoll bone of its ragdolls.
 * @invariant Calls on one world are serialized by the caller and the API expires with the world.
 */
typedef struct MoTechJoltWorld MoTechJoltWorld;

/**
 * Creates a world. Set gravity before stepping.
 * @behavior Returns a new world, or nullptr on failure. Creation errors never terminate.
 * @invariant Invalid void calls and simulation capacity errors on the world terminate the process.
 */
[[nodiscard]] MoTechJoltWorld *motech_jolt_create(void);
/**
 * Destroys a world.
 * @behavior Frees the world with its bodies and ragdolls.
 * @invariant The API table of the world is invalid after this call.
 */
void motech_jolt_destroy(MoTechJoltWorld *world);
/**
 * Exposes a world as a Physics plugin table.
 * @behavior Returns the plugin function table that drives the world.
 * @invariant Creation through the table returns ID zero on failure.
 */
[[nodiscard]] MoTechPhysicsApi motech_jolt_api(MoTechJoltWorld *world);

#endif
