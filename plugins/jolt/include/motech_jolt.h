#ifndef MOTECH_JOLT_H
#define MOTECH_JOLT_H

#include "motech/physics.h"

/**
 * @module The default Physics plugin, built on Jolt Physics 5.7. It offers every capability of the
 * contract: saved state, equal bits on every processor, driven ragdolls and level meshes.
 */

#ifdef __cplusplus
extern "C" {
#endif

/**
 * The plugin.
 * @behavior Holds the table and one share of the engine setup.
 * @invariant It outlives every world it made. Create and destroy it on one thread.
 */
typedef struct MoTechJolt MoTechJolt;

/**
 * Creates the plugin.
 * @behavior Sets the engine up at the first plugin of the process and writes the plugin.
 * @invariant Returns MOTECH_ERR_INVALID on a null argument and MOTECH_ERR_NOMEM without memory.
 */
[[nodiscard]] int motech_jolt_create(MoTechJolt **out);
/**
 * Destroys the plugin.
 * @behavior Frees the plugin and, with the last one, the engine setup. A null plugin is ignored.
 * @invariant The table of the plugin is invalid afterwards.
 */
void motech_jolt_destroy(MoTechJolt *plugin);
/**
 * The Physics plugin table.
 * @behavior Returns the table to register under MOTECH_PLUGIN_PHYSICS.
 * @invariant The table lives as long as the plugin.
 */
[[nodiscard]] const MoTechPhysicsApi *motech_jolt_api(const MoTechJolt *plugin);

#ifdef __cplusplus
}
#endif

#endif
