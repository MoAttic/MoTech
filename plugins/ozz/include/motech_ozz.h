#ifndef MOTECH_OZZ_H
#define MOTECH_OZZ_H

#include "motech/animation.h"

/**
 * @module The default Animation plugin, built on ozz-animation. It samples, blends and builds model
 * matrices with equal bits on every processor, and it solves two bone and aim targets.
 */

#ifdef __cplusplus
extern "C" {
#endif

/**
 * The plugin.
 * @behavior Holds the table, the skeletons and the clips.
 * @invariant It is not safe to call from two threads at once.
 */
typedef struct MoTechOzz MoTechOzz;

/**
 * Creates the plugin.
 * @behavior Writes a plugin without skeletons and clips.
 * @invariant Returns MOTECH_ERR_INVALID on a null argument and MOTECH_ERR_NOMEM without memory.
 */
[[nodiscard]] int motech_ozz_create(MoTechOzz **out);
/**
 * Destroys the plugin.
 * @behavior Frees the plugin with every skeleton and clip. A null plugin is ignored.
 * @invariant The table of the plugin is invalid afterwards.
 */
void motech_ozz_destroy(MoTechOzz *plugin);
/**
 * The Animation plugin table.
 * @behavior Returns the table to register under MOTECH_PLUGIN_ANIMATION.
 * @invariant The table lives as long as the plugin.
 */
[[nodiscard]] const MoTechAnimationApi *motech_ozz_api(const MoTechOzz *plugin);

#ifdef __cplusplus
}
#endif

#endif
