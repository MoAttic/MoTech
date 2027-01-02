#ifndef MOTECH_SHADOW_H
#define MOTECH_SHADOW_H

#include <stddef.h>
#include <stdint.h>

#include "motech/safety.h"
#include "motech/scene.h"
#include "motech/vec3.h"

/**
 * @module Shadow maps of real geometry. The planner turns lights and moving bodies into tiles of
 * one depth atlas. A tile holds one light and one caster. The game draws the triangles of that
 * caster with world_to_clip into the tile and src/render/light_surface.glsl reads the result. The
 * planner calls no device, allocates nothing and has no unit of length.
 *
 * Conventions: matrices are column major and clip = matrix * position. Clip depth is 0 at the near
 * side and 1 at the far side, and the nearest depth is kept. Row 0 of the atlas is its top, so
 * uv = clip.xy / clip.w * (0.5, -0.5) + 0.5 inside a tile. An atlas is cleared to 1.
 */

/**
 * The limits of a shadow plan.
 * @behavior Names the most tiles of one plan and the smallest and largest side of a tile.
 * @invariant Every side is a power of two.
 */
enum : uint32_t {
    MOTECH_SHADOW_MAX_TILES = 64,
    MOTECH_SHADOW_MIN_SIDE = 32,
    MOTECH_SHADOW_MAX_SIDE = 8192,
    MOTECH_SHADOW_MAX_ID = 1u << 24 /* a float holds every id up to here */
};

/**
 * A body that casts a shadow, such as a character, a vehicle or a projectile.
 * @behavior Bounds the triangles that the game draws into the tiles of this body.
 * @invariant The bounds only fit the tile around the body. They never shade anything. Radius is
 * greater than 0, every half extent is 0 or more and id is at most MOTECH_SHADOW_MAX_ID. With a box
 * the ball holds it, and a lamp gets its view from the box, so a wide thin body keeps a close lamp.
 */
typedef struct MoTechShadowCaster {
    MoTechVec3 center;
    float radius;
    uint32_t id;     /* the game's own number, given back in the tile */
    MoTechVec3 half; /* half the box around center, along x, y and z, or all 0 for the ball alone */
} MoTechShadowCaster;

/**
 * What the shadows of one frame may cost.
 * @behavior Bounds the atlas, its tiles and the length of a shadow. With tile_side_min equal to
 * tile_side_max a tile never changes size, so no camera move changes how sharp a shadow is.
 * @invariant The three sides are powers of two with tile_side_min <= tile_side_max <= atlas_side.
 * tile_count is from 1 to MOTECH_SHADOW_MAX_TILES and tiles_per_caster from 1 to tile_count.
 * throw_length is finite and greater than 0.
 */
typedef struct MoTechShadowBudget {
    uint32_t atlas_side;
    uint32_t tile_side_max; /* of a caster that fills the view */
    uint32_t tile_side_min; /* of a small or far one */
    uint32_t tile_count;
    uint32_t tiles_per_caster; /* the lights that give one body most, so no body takes them all */
    float throw_length; /* a shadow ends this far behind its caster, so it passes no floor below */
} MoTechShadowBudget;

/**
 * One frame for the planner.
 * @behavior Borrows the lights, the casters and the eye of every view.
 * @invariant eye_count is at least 1. Every light passes motech_light_valid.
 */
typedef struct MoTechShadowRequest {
    const MoTechLight *lights MOTECH_COUNTED_BY(light_count);
    const MoTechShadowCaster *casters MOTECH_COUNTED_BY(caster_count);
    const MoTechVec3 *eyes MOTECH_COUNTED_BY(eye_count); /* ranks the tiles, never places one */
    uint32_t light_count;
    uint32_t caster_count;
    uint32_t eye_count;
    MoTechShadowBudget budget;
} MoTechShadowRequest;

/* The vec4 rows of one tile and of one light. */
constexpr size_t MOTECH_SHADOW_TILE_ROWS = 11;
constexpr size_t MOTECH_LIGHT_ROW_ROWS = 4;

/**
 * One tile of the atlas, eleven vec4 as the shader reads it.
 * @behavior Holds how the depth pass writes and how a receiver reads one light and one caster. The
 * shadow takes strength times the light of its own light and nothing of any other, so the shadows
 * of several lights on one body are each as dark as their light is bright.
 * @invariant The side in pixels is scale times the atlas side and its corner is offset times the
 * atlas side, both exact. near_plane and far_plane count from a lamp, or from the front of the
 * caster for a sun. strength is from 0 to 1. A game may lower it, as for a body that a wall keeps
 * half in the dark. The ball holds every point that motech_shadow_project finds inside the tile, so
 * a receiver outside of it reads nothing else of the tile. Around what the tile holds lies a part
 * of the atlas that stays clear. A receiver there, or outside of the box from low to high, is not
 * shaded. The planner counts the whole tile as drawn. A game changes no other field but by
 * motech_shadow_tile_end and motech_shadow_tile_drawn.
 */
typedef struct MoTechShadowTile {
    float world_to_clip[MOTECH_MATRIX_FLOATS];
    float offset[2];     /* of the top left corner in atlas uv */
    float scale;         /* of its side, as a tile is square */
    float strength;      /* the share of its light that the caster holds off */
    float depth_bias;    /* taken off the depth of a receiver */
    float normal_offset; /* world units along the normal, times clip w */
    float near_plane;
    float far_plane;
    float light;                    /* index into the lights of the request */
    float caster;                   /* id of the caster */
    float softness;                 /* spread of the outer taps in texels */
    float throw_length;             /* the shadow fades out over the last quarter of it */
    float ball[MOTECH_VEC3_FLOATS]; /* the middle of the ball around all that the tile shades */
    float ball_square;              /* its radius, squared */
    float low[MOTECH_VEC3_FLOATS];  /* the box around all that the drawn body can shade */
    float front;                    /* the least clip depth of a receiver behind the body */
    float high[MOTECH_VEC3_FLOATS];
    float unused;
    float drawn_from[2]; /* the least clip x and y over w that read the drawn body */
    float drawn_to[2];   /* the greatest */
} MoTechShadowTile;
static_assert(sizeof(MoTechShadowTile) ==
              sizeof(float[MOTECH_SHADOW_TILE_ROWS * MOTECH_VEC4_FLOATS]));
static_assert(offsetof(MoTechShadowTile, offset) == sizeof(float[MOTECH_MATRIX_FLOATS]));
static_assert(offsetof(MoTechShadowTile, strength) ==
              sizeof(float[MOTECH_MATRIX_FLOATS + MOTECH_VEC4_FLOATS - 1]));
static_assert(offsetof(MoTechShadowTile, depth_bias) ==
              sizeof(float[MOTECH_MATRIX_FLOATS + MOTECH_VEC4_FLOATS]));
static_assert(offsetof(MoTechShadowTile, light) ==
              sizeof(float[MOTECH_MATRIX_FLOATS + 2 * MOTECH_VEC4_FLOATS]));

/**
 * The tiles of one frame.
 * @behavior Holds the tiles sorted by light, then by worth, and counts what did not fit.
 * @invariant No tile overlaps another. left_out is 0 when every shadow has its tile.
 */
typedef struct MoTechShadowPlan {
    MoTechShadowTile tiles[MOTECH_SHADOW_MAX_TILES];
    uint32_t tile_count;
    uint32_t left_out; /* pairs of light and caster that the budget had no tile for */
} MoTechShadowPlan;

/**
 * What a light row says beyond the MoTechLightFlags of its light.
 * @behavior CONSTANT_FALLOFF marks a lamp whose light does not fade with distance but by the window
 * of its range. Its radiance is already divided by the constant of its falloff.
 * @invariant Each bit is distinct from every MoTechLightFlags bit.
 */
typedef enum MoTechLightRowFlags : uint32_t {
    MOTECH_LIGHT_ROW_CONSTANT_FALLOFF = 1u << 8
} MoTechLightRowFlags;

/**
 * One light, four vec4 as the shader reads it.
 * @behavior Holds a light with the weights of the level applied and the tiles that shade it.
 * @invariant inverse_range is 0 for a directional light and greater than 0 for a lamp.
 * outer_cosine is -2 for a light that is no spot.
 */
typedef struct MoTechLightRow {
    float position[MOTECH_VEC3_FLOATS];
    float inverse_range;
    float radiance[MOTECH_VEC3_FLOATS]; /* color times intensity, after the style */
    float source_radius;
    /* the way the light travels, unit length, zero for a point light */
    float direction[MOTECH_VEC3_FLOATS];
    float outer_cosine;
    float inner_cosine;
    float first_tile;
    float tile_count;
    float flags; /* MoTechLightFlags and MoTechLightRowFlags */
} MoTechLightRow;
static_assert(sizeof(MoTechLightRow) == sizeof(float[MOTECH_LIGHT_ROW_ROWS * MOTECH_VEC4_FLOATS]));
static_assert(offsetof(MoTechLightRow, radiance) == sizeof(float[MOTECH_VEC4_FLOATS]));
static_assert(offsetof(MoTechLightRow, direction) == sizeof(float[2 * MOTECH_VEC4_FLOATS]));
static_assert(offsetof(MoTechLightRow, inner_cosine) ==
              sizeof(float[(MOTECH_LIGHT_ROW_ROWS - 1) * MOTECH_VEC4_FLOATS]));

/**
 * Plans the shadow tiles of a frame.
 * @behavior Gives a tile to each pair of a shadowed light and a caster it reaches, the pairs that
 * show most first. A pair counts by the light that arrives, with its falloff, its range and its
 * cone. A light that gives a caster hardly more than the best one past tiles_per_caster has less
 * strength, down to 0 where both give the same, so no shadow appears or goes at once when two
 * lights trade places. Every other tile has strength 1. A directional light gets a parallel tile
 * that moves in whole texels, a point or spot light one that looks from the lamp at the caster. A
 * lamp inside a caster or against it gets no tile for that caster, as with the flash of a held
 * weapon. An area light gets none. Returns MOTECH_ERR_INVALID for a broken request, which leaves
 * out unchanged.
 * @invariant The same request gives the same plan. When the atlas is full, tiles shrink to
 * tile_side_min before any pair is left out.
 */
[[nodiscard]] int motech_shadow_plan(const MoTechShadowRequest *request, MoTechShadowPlan *out);
/**
 * Ends the tile of a directional light at another depth, as for a platform whose shadow ends on the
 * floor below it.
 * @behavior Moves the far plane to `end` from the front of the caster, fades the shadow out over
 * the last `fade` of that way and fits the depth, the bias and the ball to it. Returns
 * MOTECH_ERR_INVALID for a null tile, the tile of a lamp, or an end or a fade that is not finite
 * and greater than 0.
 * @invariant A refused call writes nothing.
 */
[[nodiscard]] int motech_shadow_tile_end(MoTechShadowTile *tile, float end, float fade);
/**
 * Says which box holds every triangle that the game draws into a tile.
 * @behavior Fits low, high, front, drawn_from and drawn_to of the tile to the box, so
 * motech_shadow_tile_reaches leaves out the draws that only the clear part of the tile meets. It
 * moves no texel. Returns MOTECH_ERR_INVALID for a null tile, or a box that is not finite or is
 * turned. A box that reaches to the lamp or behind it leaves the tile as it is.
 * @invariant Call it after motech_shadow_tile_end, which counts the whole tile as drawn again.
 */
[[nodiscard]] int motech_shadow_tile_drawn(MoTechShadowTile *tile, MoTechVec3 low, MoTechVec3 high);
/**
 * Finds where a receiver reads a tile.
 * @behavior Fills the atlas uv in x and y and the depth to compare in z, and returns true. It
 * returns false for a point outside the tile, which that caster does not shade. The shader does
 * the same.
 * @invariant A refused call writes nothing.
 */
[[nodiscard]] bool motech_shadow_project(const MoTechShadowTile *tile, MoTechVec3 position,
                                         MoTechVec3 normal, MoTechVec3 *out);
/**
 * Tells how many rows of an atlas hold all of its tiles, for a target no taller than that.
 * @behavior Halves atlas_side as long as every tile still ends within the rows, so tiles that come
 * and go ask for few different heights. Gives 0 for no tile. An atlas of atlas_side columns and
 * these rows reads like the square one, since the shader finds a texel by the columns alone.
 * @invariant No tile reaches past the rows, which are never more than atlas_side.
 */
[[nodiscard]] uint32_t motech_shadow_atlas_rows(const MoTechShadowTile *tiles, uint32_t tile_count,
                                                uint32_t atlas_side);
/**
 * Packs light number `index` of a plan for the shader.
 * @behavior Applies the style of the level, if any, and finds the tiles of the light. Returns
 * MOTECH_ERR_INVALID for a broken argument or a disabled light, and MOTECH_ERR_UNSUPPORTED for an
 * area light or a lamp without a range or whose falloff is neither the inverse square nor a
 * constant alone.
 * @invariant A refused call writes nothing, so no light is lost without a code.
 */
[[nodiscard]] int motech_light_pack(const MoTechLight *light, uint32_t index,
                                    MOTECH_NULLABLE(const MoTechLevelLight *) level,
                                    const MoTechShadowPlan *plan, MoTechLightRow *out);

#endif
