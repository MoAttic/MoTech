#ifndef MOTECH_TEST_REF_PHYSICS_H
#define MOTECH_TEST_REF_PHYSICS_H

#include "motech/physics.h"

/*
 * Minimal deterministic reference Physics plugin. Spheres only, uniform gravity, semi implicit
 * Euler, no collisions and loose joints. It saves its whole world, so it proves the plugin seam
 * and the rollback checks without an engine.
 */

/* The table of the plugin. It has no state of its own. */
const MoTechPhysicsApi *ref_physics_api(void);

#endif
