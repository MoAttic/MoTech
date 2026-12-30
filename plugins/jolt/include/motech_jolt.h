#ifndef MOTECH_JOLT_H
#define MOTECH_JOLT_H

#include "motech/physics.h"
#include "motech/ragdoll_profile.h"
#include "motech/safety.h"

/**
 * @module The default Physics plugin, built on Jolt Physics 5.7. It offers every capability of the
 * contract: saved state, equal bits, ragdolls, level meshes, body joints, contacts and compounds.
 * ragdoll_create returns MOTECH_ERR_INVALID for a bone with a mass outside 0.1 to 1000, a radius,
 * half height or half extent outside 0.02 to 2, or a joint anchor more than 4 from the center of
 * its bone, and state_restore returns MOTECH_ERR_FORMAT for a state with such a bone. While the
 * two anchors of any joint of a driven ragdoll are more than 1 apart, all its motors are limp.
 * One step runs the collision steps of the config, each an equal share of the tick. The plugin
 * applies no ragdoll profile by itself: a game asks motech_ragdoll_profile_grounded and writes it
 * into its descriptions.
 */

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
[[nodiscard]] const MoTechPhysicsApi *motech_jolt_api(const MoTechJolt *plugin MOTECH_BORROWED);

/**
 * The use of the scratch memory of a world.
 * @behavior Sizes are in bytes. The fallbacks count the allocations of a step that went to the
 * heap.
 * @invariant The peak is at most the block, and the counts never fall while the world lives.
 */
typedef struct MoTechJoltScratch {
    uint64_t block_bytes;
    uint64_t peak_bytes;
    uint64_t heap_fallbacks;
} MoTechJoltScratch;

/**
 * Reads the scratch use of a world of this plugin.
 * @behavior Writes the block size, the most of it that was ever in use and the heap fallbacks.
 * @invariant Returns MOTECH_ERR_INVALID on a null argument. Do not call it during a step.
 */
[[nodiscard]] int motech_jolt_scratch(const MoTechPhysicsWorld *world, MoTechJoltScratch *out);

#endif
