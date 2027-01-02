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
 * Tells whether a lamp can stand before a face of a draw.
 * @behavior Returns false for a lamp behind the plane of every face. box is around the draw and
 * faces around the unit normals of its faces. A directional light passes, and so does a lamp close
 * to a plane, since a shader that measures its face on the screen rounds it.
 * @invariant False only when the way from every point of the box to the lamp leans away from every
 * normal in faces.
 */
[[nodiscard]] bool motech_light_row_faces(const MoTechLightRow *row, const MoTechLightBox *box,
                                          const MoTechLightBox *faces);
/**
 * Tells whether a point of a box can read a shadow tile.
 * @behavior Returns false when the ball or one side of the tile keeps the whole box out, or when
 * the tile has no strength. The same for a box that only the clear part of the tile meets, when the
 * game said what it draws (motech_shadow_tile_drawn). It counts the step that a receiver takes
 * along its normal and the spread of the taps.
 * @invariant False only when the tile holds no light off at any point of the box, with any normal
 * of unit length.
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
/**
 * A run of shadow tiles that stand beside each other.
 * @behavior Names its tiles by their numbers, from first up to end and without end.
 * @invariant first is end for a run without a tile.
 */
typedef struct MoTechTileRun {
    uint32_t first, end;
} MoTechTileRun;
/**
 * Finds the tiles of a light that motech_shadow_run of light_surface.glsl has to read on a box.
 * @behavior Gives the shortest run that holds every tile of the light that reaches the box. tiles
 * are those that the row was packed with, tile_count in all.
 * @invariant A tile of the light outside of the run reaches no point of the box.
 */
[[nodiscard]] MoTechTileRun motech_light_row_tiles(const MoTechLightRow *row,
                                                   MOTECH_NULLABLE(const MoTechShadowTile *) tiles,
                                                   uint32_t tile_count, const MoTechLightBox *box);

#endif
