#ifndef MOTECH_PHYSICS_JOLT_H
#define MOTECH_PHYSICS_JOLT_H

#include "motech/physics.h"

typedef struct MoTechJoltWorld MoTechJoltWorld;

/* Each world supports 4096 live bodies. Set gravity before stepping.
 * Invalid void calls and simulation capacity errors terminate the process.
 * Creation returns null or ID zero on failure. A world owns its ragdoll bones.
 * Serialize calls on each world. The API expires when its world is destroyed. */
[[nodiscard]] MoTechJoltWorld *motech_jolt_create(void);
void motech_jolt_destroy(MoTechJoltWorld *world);
[[nodiscard]] MoTechPhysicsApi motech_jolt_api(MoTechJoltWorld *world);

#endif
