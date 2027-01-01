#ifndef MOTECH_LIGHT_REACH_H
#define MOTECH_LIGHT_REACH_H

#include "motech/shadow.h"

/**
 * @module Which lights and shadow tiles can change a pixel of one draw. A renderer hands its shader
 * those alone, so no pixel steps through the lights of the whole level. Every answer errs toward
 * true: what is left out gives each point of the box exactly nothing, and the picture stays the
 * same.
 */

/**
 * The box around all points of a draw, in the space the lights are in.
 * @behavior Bounds what the draw covers.
 * @invariant low is at most high on every axis.
 */
typedef struct MoTechLightBox {
    MoTechVec3 low, high;
} MoTechLightBox;

/**
 * Tells whether a light can reach a point of a box.
 * @behavior Returns false for a lamp whose range or whose cone ends before the box. A directional
 * light reaches every box.
 * @invariant False only when motech_light_reach of light_surface.glsl is black at every point of
 * the box.
 */
[[nodiscard]] bool motech_light_row_reaches(const MoTechLightRow *row, const MoTechLightBox *box);
/**
 * Tells whether a point of a box can read a shadow tile.
 * @behavior Returns false when the ball or one side of the tile keeps the whole box out, or when
 * the tile has no strength. It counts the step that a receiver takes along its normal.
 * @invariant False only when motech_shadow_project refuses every point of the box with every normal
 * of unit length, or when the tile holds no light off.
 */
[[nodiscard]] bool motech_shadow_tile_reaches(const MoTechShadowTile *tile,
                                              const MoTechLightBox *box);
/**
 * Tells whether the shadow of a light can fall on a box.
 * @behavior Asks motech_shadow_tile_reaches for each tile of the light. tiles are those that the
 * row was packed with, tile_count in all.
 * @invariant False for a light without a tile.
 */
[[nodiscard]] bool motech_light_row_shades(const MoTechLightRow *row,
                                           MOTECH_NULLABLE(const MoTechShadowTile *) tiles,
                                           uint32_t tile_count, const MoTechLightBox *box);

#endif
