#include "motech/light_reach.h"

#include <math.h>

#include "scene_const.h"
#include "scene_math.h"

/* The tests of a box against a light and a shadow tile. */

/** How much farther than it shines a lamp counts, so the rounding of a pixel never meets the bound.
 */
constexpr float SPARE_RATIO = 1.001f;
/** The same for a cone, in world units. */
constexpr float SPARE_UNITS = 0.01f;
/** How far behind a face a lamp has to stand, as a share of its distance to the draw. */
constexpr float SPARE_LEAN = 0.02f;
/** The corners of a box, one bit for each axis. */
enum : uint32_t { HIGH_X = 1, HIGH_Y = 2, HIGH_Z = 4, BOX_CORNERS = 8 };
/** The sides of a tile: two for x, two for y, the near one and the far one. */
constexpr size_t SIDES = 6;
constexpr size_t SIDE_NEAR = 4;
constexpr size_t SIDE_FAR = 5;
constexpr size_t AXES = 3;
constexpr size_t CLIP_W = 3;

/** How far a value lies outside a span, 0 inside it. */
static float outside(float value, float low, float high) {
    return fmaxf(fmaxf(low - value, value - high), 0.0f);
}

/** The square of the distance from a point to a box. */
static float box_square(const MoTechLightBox *box, const float point[MOTECH_VEC3_FLOATS]) {
    const MoTechVec3 off = {outside(point[0], box->low.x, box->high.x),
                            outside(point[1], box->low.y, box->high.y),
                            outside(point[2], box->low.z, box->high.z)};
    return motech_vec3_dot(off, off);
}

/** True when a part of the ball around a box lies in the cone of a row. */
static bool cone_meets(const MoTechLightRow *row, const MoTechLightBox *box) {
    const float cosine = row->outer_cosine;
    if (cosine <= 0.0f) {
        return true; /* no cone, or one as wide as half of all ways */
    }
    const MoTechVec3 half = motech_vec3_scale(motech_vec3_sub(box->high, box->low), 0.5f);
    const MoTechVec3 middle = motech_vec3_add(box->low, half);
    const MoTechVec3 off = {middle.x - row->position[0], middle.y - row->position[1],
                            middle.z - row->position[2]};
    const MoTechVec3 axis = {row->direction[0], row->direction[1], row->direction[2]};
    const float along = motech_vec3_dot(off, axis);
    const float aside = sqrtf(fmaxf(motech_vec3_dot(off, off) - along * along, 0.0f));
    const float sine = sqrtf(fmaxf(1.0f - cosine * cosine, 0.0f));
    const float radius = sqrtf(motech_vec3_dot(half, half));
    return cosine * aside - sine * along <= radius * SPARE_RATIO + SPARE_UNITS;
}

bool motech_light_row_reaches(const MoTechLightRow *row, const MoTechLightBox *box) {
    const float inverse = row->inverse_range;
    if (!(inverse > 0.0f)) {
        return true;
    }
    return box_square(box, row->position) * inverse * inverse < SPARE_RATIO && cone_meets(row, box);
}

/** The largest product of a value of one span and a value of another. */
static float most_product(float low, float high, float from, float to) {
    return fmaxf(fmaxf(low * from, low * to), fmaxf(high * from, high * to));
}

bool motech_light_row_faces(const MoTechLightRow *row, const MoTechLightBox *box,
                            const MoTechLightBox *faces) {
    if (!(row->inverse_range > 0.0f)) {
        return true;
    }
    const float *at = row->position;
    /* The ways from the box to the lamp, as a box of their own. */
    const MoTechVec3 low = {at[0] - box->high.x, at[1] - box->high.y, at[2] - box->high.z};
    const MoTechVec3 high = {at[0] - box->low.x, at[1] - box->low.y, at[2] - box->low.z};
    const float toward = most_product(faces->low.x, faces->high.x, low.x, high.x) +
                         most_product(faces->low.y, faces->high.y, low.y, high.y) +
                         most_product(faces->low.z, faces->high.z, low.z, high.z);
    const MoTechVec3 farthest = {fmaxf(fabsf(low.x), fabsf(high.x)),
                                 fmaxf(fabsf(low.y), fabsf(high.y)),
                                 fmaxf(fabsf(low.z), fabsf(high.z))};
    return toward >= -SPARE_LEAN * motech_vec3_length(farthest);
}

/** One row of the matrix of a tile, times a point. */
static float clip_at(const MoTechShadowTile *tile, size_t row, MoTechVec3 at) {
    const float *m = tile->world_to_clip + row;
    return m[CELL_XX] * at.x + m[CELL_XY] * at.y + m[CELL_XZ] * at.z + m[CELL_XT];
}

/** How fast clip x, y or z and clip w can grow together over one world unit. */
static float clip_slope(const MoTechShadowTile *tile, size_t row) {
    float slope = 0.0f;
    for (size_t axis = 0; axis < AXES; axis++) {
        const float *m = tile->world_to_clip + axis * MAT4_SIDE_CELLS;
        slope += fabsf(m[row]) + fabsf(m[CLIP_W]);
    }
    return slope;
}

/** Corner number `corner` of a box. Each bit takes the high end of an axis. */
static MoTechVec3 corner_at(const MoTechLightBox *box, uint32_t corner) {
    MoTechVec3 at = box->low;
    if ((corner & HIGH_X) != 0) {
        at.x = box->high.x;
    }
    if ((corner & HIGH_Y) != 0) {
        at.y = box->high.y;
    }
    if ((corner & HIGH_Z) != 0) {
        at.z = box->high.z;
    }
    return at;
}

/** True when no side of what the tile holds has the whole box behind it. Each side is linear over
 * the box. */
static bool sides_meet(const MoTechShadowTile *tile, const MoTechLightBox *box) {
    float most[SIDES];
    for (size_t side = 0; side < SIDES; side++) {
        most[side] = -INFINITY;
    }
    float deepest = 0.0f;
    for (uint32_t corner = 0; corner < BOX_CORNERS; corner++) {
        const MoTechVec3 at = corner_at(box, corner);
        const float w = clip_at(tile, CLIP_W, at);
        const float z = clip_at(tile, 2, at);
        for (size_t axis = 0; axis < 2; axis++) {
            const float value = clip_at(tile, axis, at);
            most[2 * axis] = fmaxf(most[2 * axis], w * tile->drawn_to[axis] - value);
            most[2 * axis + 1] = fmaxf(most[2 * axis + 1], value - w * tile->drawn_from[axis]);
        }
        most[SIDE_NEAR] = fmaxf(most[SIDE_NEAR], z - w * tile->front);
        most[SIDE_FAR] = fmaxf(most[SIDE_FAR], w - z);
        deepest = fmaxf(deepest, fabsf(w));
    }
    /* A receiver is looked up this far off its place. */
    const float step = fabsf(tile->normal_offset) * deepest;
    bool meets = true;
    for (size_t side = 0; side < SIDES; side++) {
        meets = meets && most[side] + clip_slope(tile, side / 2) * step > 0.0f;
    }
    return meets;
}

/** True when a box meets the one around all that the drawn body can shade. */
static bool shade_meets(const MoTechShadowTile *tile, const MoTechLightBox *box) {
    const float *low = tile->low, *high = tile->high;
    const bool x = box->low.x <= high[0] && box->high.x >= low[0];
    const bool y = box->low.y <= high[1] && box->high.y >= low[1];
    const bool z = box->low.z <= high[2] && box->high.z >= low[2];
    return x && y && z;
}

bool motech_shadow_tile_reaches(const MoTechShadowTile *tile, const MoTechLightBox *box) {
    if (!(tile->strength > 0.0f) || !shade_meets(tile, box)) {
        return false;
    }
    if (!(box_square(box, tile->ball) < tile->ball_square)) {
        return false;
    }
    return sides_meet(tile, box);
}

bool motech_light_row_shades(const MoTechLightRow *row,
                             MOTECH_NULLABLE(const MoTechShadowTile *) tiles, uint32_t tile_count,
                             const MoTechLightBox *box) {
    if (!tiles) {
        return false;
    }
    const uint32_t first = (uint32_t)row->first_tile;
    const uint32_t end = first + (uint32_t)row->tile_count;
    bool shades = false;
    for (uint32_t i = first; i < end && i < tile_count && !shades; i++) {
        shades = motech_shadow_tile_reaches(&tiles[i], box);
    }
    return shades;
}

MoTechTileRun motech_light_row_tiles(const MoTechLightRow *row,
                                     MOTECH_NULLABLE(const MoTechShadowTile *) tiles,
                                     uint32_t tile_count, const MoTechLightBox *box) {
    MoTechTileRun run = {0};
    if (!tiles) {
        return run;
    }
    const uint32_t first = (uint32_t)row->first_tile;
    const uint32_t end = first + (uint32_t)row->tile_count;
    for (uint32_t i = first; i < end && i < tile_count; i++) {
        if (motech_shadow_tile_reaches(&tiles[i], box)) {
            run.first = run.end > 0 ? run.first : i;
            run.end = i + 1;
        }
    }
    return run;
}
