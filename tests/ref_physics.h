#ifndef MOTECH_TEST_REF_PHYSICS_H
#define MOTECH_TEST_REF_PHYSICS_H

#include "motech/physics.h"

/*
 * Minimal deterministic reference Physics plugin. Spheres only, uniform gravity,
 * semi implicit Euler, no collisions. It exists to prove the plugin seam.
 */
typedef struct RefWorld RefWorld;

RefWorld *ref_physics_create(void);
void ref_physics_destroy(RefWorld *world);
void ref_physics_api(RefWorld *world, MoTechPhysicsApi *out);

#endif
