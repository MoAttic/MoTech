#include "motech/shadow.h"

#include <math.h>

#include "scene_const.h"
#include "scene_math.h"

/* The planner of the shadow atlas, and the rows that the shader reads. */

/** A lamp nearer to a caster than its radius over this has no view of the whole caster. */
constexpr float MAX_CASTER_SINE = 0.9f;
/** The share of the view from which a caster takes the largest tile. */
constexpr float FULL_COVER_RATIO = 0.25f;
/** Texels around the caster for the snap and the outer taps. */
constexpr uint32_t BORDER_TEXELS = 4;
constexpr float MAX_SOFTNESS_TEXELS = 3.0f;
/** How far a receiver moves along its normal, in texels, so that a surface does not shade itself.
 */
constexpr float NORMAL_OFFSET_TEXELS = 1.5f;
constexpr float DEPTH_BIAS_TEXELS = 0.5f;
constexpr float NO_CONE_COSINE = -2.0f;
/** How many times the light of the best one left out a light needs for its whole shadow. */
constexpr float FULL_STRENGTH_RATIO = 1.25f;
/** The widest view of a box: the slope from the view axis to its outermost corner. */
constexpr float MAX_BOX_SLOPE = 4.0f;
/** The share of its throw over which a shadow fades out, as light_surface.glsl has it. */
constexpr float FADE_RATIO = 0.25f;
/** How much wider than its tile a ball is, so the rounding of a pixel never meets its edge. */
constexpr float BALL_SPARE_RATIO = 1.001f;
/** How many texels past its softest tap a receiver still reads, with the rounding to a texel. */
constexpr float EDGE_SPARE_TEXELS = 1.5f;
/** How far before the body a receiver still counts as behind it, in clip depth. */
constexpr float FRONT_SPARE_DEPTH = 0.01f;

/** A light and a caster that share a tile. */
typedef struct Pair {
    uint32_t light;  /* index */
    uint32_t caster; /* index */
    float worth;     /* the light that arrives, times the share of the view */
    float cover;     /* the share of the nearest view that the caster fills */
    float strength;  /* the share of its light that the shadow takes */
    uint32_t side;   /* in smallest tiles */
    uint32_t x, y;   /* in smallest tiles */
} Pair;

/** The pairs that show most, in falling order of worth. */
typedef struct Selection {
    Pair pair[MOTECH_SHADOW_MAX_TILES];
    uint32_t count;
    uint32_t limit;
    uint32_t left_out;
    float next_worth; /* of the best pair left out, 0 for none */
} Selection;

/** The view of a tile: its axes, its size and its place along the forward axis. */
typedef struct TileView {
    MoTechVec3 right, up, forward;
    MoTechVec3 origin;
    float half; /* half the width, at a distance of 1 for a lamp */
    float near_plane, far_plane;
    float middle; /* the depth of a caster from its lamp */
} TileView;

/** True for a side that the atlas can be divided into. */
static bool side_valid(uint32_t side) {
    return side >= MOTECH_SHADOW_MIN_SIDE && side <= MOTECH_SHADOW_MAX_SIDE &&
           (side & (side - 1u)) == 0;
}

/** True for a budget whose sides nest and whose count and length are usable. */
static bool budget_valid(const MoTechShadowBudget *b) {
    bool sides =
        side_valid(b->atlas_side) && side_valid(b->tile_side_max) && side_valid(b->tile_side_min);
    bool nested = b->tile_side_min <= b->tile_side_max && b->tile_side_max <= b->atlas_side;
    bool counted = b->tile_count > 0 && b->tile_count <= MOTECH_SHADOW_MAX_TILES;
    bool shared = b->tiles_per_caster > 0 && b->tiles_per_caster <= b->tile_count;
    bool thrown = isfinite(b->throw_length) && b->throw_length > 0.0f;
    bool shaped = sides && nested && counted;
    return shaped && shared && thrown;
}

/** True when each counted array of the request exists. */
static bool arrays_valid(const MoTechShadowRequest *r) {
    bool lit = r->light_count == 0 || r->lights;
    bool cast = r->caster_count == 0 || r->casters;
    bool seen = r->eye_count > 0 && r->eyes;
    bool filled = lit && cast && seen;
    return filled && r->light_count <= MOTECH_SHADOW_MAX_ID;
}

/** True when every light, caster and eye of the request is usable. */
static bool contents_valid(const MoTechShadowRequest *r) {
    for (uint32_t i = 0; i < r->light_count; i++) {
        if (!motech_light_valid(&r->lights[i])) {
            return false;
        }
    }
    for (uint32_t i = 0; i < r->caster_count; i++) {
        const MoTechShadowCaster *c = &r->casters[i];
        bool shapeless = !finite3(c->center) || !isfinite(c->radius) || !(c->radius > 0.0f);
        float least = fminf(c->half.x, fminf(c->half.y, c->half.z));
        bool turned = !finite3(c->half) || least < 0.0f;
        if (shapeless || turned || c->id > MOTECH_SHADOW_MAX_ID) {
            return false;
        }
    }
    for (uint32_t i = 0; i < r->eye_count; i++) {
        if (!finite3(r->eyes[i])) {
            return false;
        }
    }
    return true;
}

/** The share of its light that a cone sends to the side of a ball nearest to its axis, 0 for a ball
 * outside. The ball lies along the unit vector and sine is that of the angle it fills. */
static float cone_share(const MoTechLight *light, MoTechVec3 along, float sine) {
    MoTechVec3 axis = motech_vec3_normalize(light->direction);
    float angle = acosf(clampf(motech_vec3_dot(axis, along), -1.0f, 1.0f));
    float least = maxf(angle - asinf(sine), 0.0f);
    if (!(least < light->outer_cone)) {
        return 0.0f;
    }
    float outer = cosf(light->outer_cone);
    float span = cosf(light->inner_cone) - outer;
    float t = span > MIN_CONE_SPAN_COSINE ? clampf((cosf(least) - outer) / span, 0.0f, 1.0f) : 1.0f;
    return t * t * (SMOOTHSTEP_SLOPE_RATIO - 2.0f * t);
}

/** The share of its light that the falloff of a lamp leaves at a caster. The range counts to the
 * near side, so a lamp that only grazes a caster gives it little and never nothing. */
static float falloff_share(const MoTechLight *light, float distance, float gap) {
    const MoTechAttenuation *a = &light->attenuation;
    float squares = distance * distance + light->source_radius * light->source_radius;
    float denom = a->constant + a->linear * distance + a->quadratic * squares;
    float share = 1.0f / maxf(denom, MIN_ATTENUATION_DENOM);
    if (a->range > 0.0f) {
        float part = gap / a->range;
        float window = 1.0f - part * part * part * part;
        share *= window * window;
    }
    return share;
}

/** True for a caster that states a box. */
static bool boxed(const MoTechShadowCaster *c) {
    return fmaxf(c->half.x, fmaxf(c->half.y, c->half.z)) > 0.0f;
}

/** The corners of a box, and the bit of a corner number that takes the high side of each axis. */
constexpr uint32_t BOX_CORNERS = 8;
constexpr uint32_t HIGH_X = 1;
constexpr uint32_t HIGH_Y = 2;
constexpr uint32_t HIGH_Z = 4;

/** How a lamp sees the box of a caster along the line to its center. */
typedef struct BoxFit {
    float slope; /* from the view axis to the outermost corner */
    float near_depth, far_depth;
} BoxFit;

/** Fits a view around a box. False for a corner beside or behind the lamp, or for too wide a view.
 */
static bool box_fit(const MoTechLight *light, const MoTechShadowCaster *c, BoxFit *out) {
    MoTechVec3 along = motech_vec3_sub(c->center, light->position);
    MoTechVec3 forward = motech_vec3_normalize(along);
    MoTechVec3 right = side_of(forward);
    MoTechVec3 up = motech_vec3_cross(forward, right);
    *out = (BoxFit){.near_depth = FAR_DISTANCE};
    for (uint32_t i = 0; i < BOX_CORNERS; i++) {
        MoTechVec3 reach = motech_vec3_scale(c->half, -1.0f);
        if ((i & HIGH_X) != 0) {
            reach.x = c->half.x;
        }
        if ((i & HIGH_Y) != 0) {
            reach.y = c->half.y;
        }
        if ((i & HIGH_Z) != 0) {
            reach.z = c->half.z;
        }
        MoTechVec3 corner = motech_vec3_add(along, reach);
        float depth = motech_vec3_dot(forward, corner);
        if (!(depth > 0.0f)) {
            return false;
        }
        float side =
            fmaxf(fabsf(motech_vec3_dot(right, corner)), fabsf(motech_vec3_dot(up, corner)));
        out->slope = fmaxf(out->slope, side / depth);
        out->near_depth = fminf(out->near_depth, depth);
        out->far_depth = fmaxf(out->far_depth, depth);
    }
    return out->slope <= MAX_BOX_SLOPE;
}

/** How far the surface of a box lies from a point, 0 inside it. */
static float box_gap(const MoTechShadowCaster *c, MoTechVec3 point) {
    MoTechVec3 away = motech_vec3_sub(point, c->center);
    return motech_vec3_length(motech_vec3(fmaxf(fabsf(away.x) - c->half.x, 0.0f),
                                          fmaxf(fabsf(away.y) - c->half.y, 0.0f),
                                          fmaxf(fabsf(away.z) - c->half.z, 0.0f)));
}

/** True for a light that can shade at all: it is on, it casts and it has no area. */
static bool light_shades(const MoTechLight *light) {
    const uint32_t off = MOTECH_LIGHT_NO_SHADOW | MOTECH_LIGHT_DISABLED;
    return (light->flags & off) == 0 && light->type != MOTECH_LIGHT_AREA;
}

/** True for a lamp in or so near to a caster that no view from it holds the whole caster. */
static bool too_near(const MoTechLight *light, const MoTechShadowCaster *caster, float distance,
                     float gap) {
    if (boxed(caster)) {
        BoxFit fit;
        return !(gap > light->source_radius) || !box_fit(light, caster, &fit);
    }
    return !isfinite(distance) || !(caster->radius < distance * MAX_CASTER_SINE) ||
           gap < light->source_radius;
}

/** The light that arrives at a caster, 0 when the pair takes no tile. */
static float arrival(const MoTechLight *light, const MoTechShadowCaster *caster) {
    if (!light_shades(light)) {
        return 0.0f;
    }
    float peak = motech_vec3_largest(light->color) * light->intensity;
    if (light->type == MOTECH_LIGHT_DIRECTIONAL) {
        return peak;
    }
    MoTechVec3 along = motech_vec3_sub(caster->center, light->position);
    float distance = motech_vec3_length(along);
    float range = light->attenuation.range;
    float gap = boxed(caster) ? box_gap(caster, light->position) : distance - caster->radius;
    /* most lamps of a level are too far, so this comes before the costly fit of the box */
    if (range > 0.0f && gap >= range) {
        return 0.0f;
    }
    if (too_near(light, caster, distance, gap)) {
        return 0.0f;
    }
    float share = falloff_share(light, distance, gap);
    if (light->type == MOTECH_LIGHT_SPOT) {
        float sine = fminf(caster->radius / distance, 1.0f);
        share *= cone_share(light, motech_vec3_normalize(along), sine);
    }
    return peak * share;
}

/** The share of the nearest view that a caster fills, at most 1. */
static float cover_of(const MoTechShadowRequest *r, const MoTechShadowCaster *caster) {
    float nearest = FAR_DISTANCE;
    for (uint32_t i = 0; i < r->eye_count; i++) {
        nearest = fminf(nearest, motech_vec3_length(motech_vec3_sub(r->eyes[i], caster->center)));
    }
    return caster->radius / maxf(nearest, caster->radius);
}

/** Puts a pair in its place by worth. Of two equal ones the earlier stays in front. */
static void select_pair(Selection *s, const Pair *pair) {
    if (s->count >= s->limit || s->count >= MOTECH_SHADOW_MAX_TILES) {
        s->left_out++;
        if (s->count == 0 || !(pair->worth > s->pair[s->count - 1u].worth)) {
            s->next_worth = maxf(pair->worth, s->next_worth);
            return;
        }
        s->count--;
        s->next_worth = maxf(s->pair[s->count].worth, s->next_worth);
    }
    uint32_t at = s->count;
    while (at > 0 && pair->worth > s->pair[at - 1u].worth) {
        s->pair[at] = s->pair[at - 1u];
        at--;
    }
    s->pair[at] = *pair;
    s->count++;
}

/** The strength of a shadow by its worth over that of the best one left out: 0 where they are even.
 */
static float strength_of(float worth, float next_worth) {
    if (!(next_worth > 0.0f)) {
        return 1.0f;
    }
    return clampf((worth / next_worth - 1.0f) / (FULL_STRENGTH_RATIO - 1.0f), 0.0f, 1.0f);
}

/** Selects the pairs that show most, from the strongest lights of each caster. */
static void select_pairs(const MoTechShadowRequest *r, Selection *s) {
    for (uint32_t c = 0; c < r->caster_count; c++) {
        float cover = cover_of(r, &r->casters[c]);
        Selection own = {.limit = r->budget.tiles_per_caster};
        for (uint32_t l = 0; l < r->light_count; l++) {
            float light = arrival(&r->lights[l], &r->casters[c]);
            const Pair pair = {.light = l, .caster = c, .worth = light * cover, .cover = cover};
            if (light > 0.0f) {
                select_pair(&own, &pair);
            }
        }
        s->left_out += own.left_out;
        for (uint32_t i = 0; i < own.count; i++) {
            own.pair[i].strength = strength_of(own.pair[i].worth, own.next_worth);
            select_pair(s, &own.pair[i]);
        }
    }
}

/** Gives every pair a side by its cover, then shrinks and at last drops pairs until all fit. */
static void size_pairs(const MoTechShadowBudget *b, Selection *s) {
    uint32_t largest = b->tile_side_max / b->tile_side_min;
    uint32_t across = b->atlas_side / b->tile_side_min;
    uint32_t used = 0;
    for (uint32_t i = 0; i < s->count; i++) {
        uint32_t side = largest;
        float cover = s->pair[i].cover;
        while (side > 1u && cover < FULL_COVER_RATIO) {
            side /= 2u;
            cover *= 2.0f;
        }
        s->pair[i].side = side;
        used += side * side;
    }
    while (used > across * across) {
        uint32_t at = 0;
        for (uint32_t i = 1; i < s->count; i++) {
            at = s->pair[i].side >= s->pair[at].side ? i : at;
        }
        uint32_t side = s->pair[at].side;
        used -= side * side;
        if (side > 1u) {
            s->pair[at].side = side / 2u;
            used += side / 2u * (side / 2u);
        } else {
            s->count--; /* all have the smallest side, so `at` is the last and least one */
            s->left_out++;
        }
    }
}

/** Every second bit of a cell number, from the lowest, as one coordinate. */
static uint32_t even_bits(uint32_t cell) {
    uint32_t out = 0;
    for (uint32_t bit = 0; cell >> (2u * bit) != 0; bit++) {
        out |= (cell >> (2u * bit) & 1u) << bit;
    }
    return out;
}

/** Places the tiles from the largest to the smallest along a Z curve, so squares never overlap. */
static void place_pairs(const MoTechShadowBudget *b, Selection *s) {
    uint32_t cell = 0;
    for (uint32_t side = b->tile_side_max / b->tile_side_min; side > 0; side /= 2u) {
        for (uint32_t i = 0; i < s->count; i++) {
            if (s->pair[i].side == side) {
                s->pair[i].x = even_bits(cell);
                s->pair[i].y = even_bits(cell >> 1u);
                cell += side * side;
            }
        }
    }
}

/** Sorts the pairs by light and keeps their order of worth inside one light. */
static void sort_pairs(Selection *s) {
    for (uint32_t i = 1; i < s->count; i++) {
        Pair pair = s->pair[i];
        uint32_t at = i;
        while (at > 0 && s->pair[at - 1u].light > pair.light) {
            s->pair[at] = s->pair[at - 1u];
            at--;
        }
        s->pair[at] = pair;
    }
}

/** Moves a coordinate to a whole step. */
static float snap(float v, float step) {
    return floorf(v / step + 0.5f) * step;
}

/** Turns the forward axis of a view into its two other axes. */
static void aim_view(TileView *view, MoTechVec3 forward) {
    view->forward = forward;
    view->right = side_of(forward);
    view->up = motech_vec3_cross(forward, view->right);
}

/** The view of a directional light on a caster, which moves in whole texels. */
static TileView sun_view(const MoTechLight *light, const MoTechShadowCaster *caster, float border,
                         float side, float throw_length) {
    TileView v = {.half = caster->radius * border,
                  .far_plane = 2.0f * caster->radius + throw_length};
    aim_view(&v, motech_vec3_normalize(light->direction));
    float texel = 2.0f * v.half / side;
    float x = snap(motech_vec3_dot(v.right, caster->center), texel);
    float y = snap(motech_vec3_dot(v.up, caster->center), texel);
    float front = motech_vec3_dot(v.forward, caster->center) - caster->radius;
    v.origin = motech_vec3_add(motech_vec3_scale(v.right, x), motech_vec3_scale(v.up, y));
    v.origin = motech_vec3_add(v.origin, motech_vec3_scale(v.forward, front));
    return v;
}

/** The view from a lamp on a caster. */
static TileView lamp_view(const MoTechLight *light, const MoTechShadowCaster *caster, float border,
                          float throw_length) {
    MoTechVec3 along = motech_vec3_sub(caster->center, light->position);
    float distance = motech_vec3_length(along);
    float range = light->attenuation.range;
    TileView v = {.origin = light->position};
    float back = distance + caster->radius;
    BoxFit fit;
    if (boxed(caster) && box_fit(light, caster, &fit)) {
        v.half = fit.slope * border;
        v.near_plane = fit.near_depth;
        v.middle = distance;
        back = fit.far_depth;
    } else {
        float sine = caster->radius / distance;
        v.half = sine / sqrtf(1.0f - sine * sine) * border;
        v.near_plane = distance - caster->radius;
        v.middle = v.near_plane + caster->radius;
    }
    float end = back + throw_length;
    v.far_plane = range > 0.0f ? fminf(end, range) : end;
    aim_view(&v, motech_vec3_normalize(along));
    return v;
}

/** Writes one row of a column major matrix: an axis, scaled, and the offset of the origin. */
static void put_row(float m[MAT4_CELLS], size_t row, MoTechVec3 axis, float shift) {
    m[row] = axis.x;
    m[MAT4_SIDE_CELLS + row] = axis.y;
    m[2u * MAT4_SIDE_CELLS + row] = axis.z;
    m[CELL_XT + row] = shift;
}

/** Writes the matrix of a view. The depth of a lamp is that of a perspective, of a sun even. */
static void put_matrix(float m[MAT4_CELLS], const TileView *v, bool lamp) {
    const size_t depth_row = 2;
    const size_t w_row = MAT4_SIDE_CELLS - 1u;
    MoTechVec3 right = motech_vec3_scale(v->right, 1.0f / v->half);
    MoTechVec3 up = motech_vec3_scale(v->up, 1.0f / v->half);
    float at = motech_vec3_dot(v->forward, v->origin);
    float span = v->far_plane - v->near_plane;
    float slope = lamp ? v->far_plane / span : 1.0f / span;
    float start = lamp ? -v->near_plane * slope : 0.0f;
    put_row(m, 0, right, -motech_vec3_dot(right, v->origin));
    put_row(m, 1, up, -motech_vec3_dot(up, v->origin));
    put_row(m, depth_row, motech_vec3_scale(v->forward, slope), start - at * slope);
    MoTechVec3 w_axis = lamp ? v->forward : motech_vec3(0.0f, 0.0f, 0.0f);
    put_row(m, w_row, w_axis, lamp ? -at : 1.0f);
}

/** One axis of a tile: a row of its matrix without the offset. */
static MoTechVec3 tile_axis(const MoTechShadowTile *tile, size_t row) {
    const float *m = tile->world_to_clip;
    return motech_vec3(m[row], m[MAT4_SIDE_CELLS + row], m[2u * MAT4_SIDE_CELLS + row]);
}

/** True for the tile of a lamp, whose clip w grows with the distance. */
static bool tile_of_lamp(const MoTechShadowTile *tile) {
    const MoTechVec3 away = tile_axis(tile, MAT4_SIDE_CELLS - 1u);
    return motech_vec3_dot(away, away) > 0.0f;
}

/**
 * Puts the ball around the volume of a tile: a cut pyramid for a lamp and a box for a sun. A
 * receiver is looked up a little off its place, so the ball is larger by that.
 */
static void put_ball(MoTechShadowTile *tile) {
    const float *m = tile->world_to_clip;
    const bool lamp = tile_of_lamp(tile);
    const MoTechVec3 right = tile_axis(tile, 0), up = tile_axis(tile, 1),
                     ahead = tile_axis(tile, 2);
    /* The rows stand square to each other, so each gives the place of the origin along its own
     * axis. */
    const float right_square = motech_vec3_dot(right, right), up_square = motech_vec3_dot(up, up);
    const float ahead_square = motech_vec3_dot(ahead, ahead);
    const float half = 1.0f / sqrtf(right_square);
    const MoTechVec3 forward = motech_vec3_scale(ahead, 1.0f / sqrtf(ahead_square));
    const float from = tile->near_plane, to = tile->far_plane;
    /* A lamp sees wider the farther it looks. */
    const float near_wide = lamp ? from : 1.0f;
    const float far_wide = lamp ? to : 1.0f;
    const float near_half = half * near_wide, far_half = half * far_wide;
    const float near_corner = 2.0f * near_half * near_half, far_corner = 2.0f * far_half * far_half;
    const float span = to - from;
    /* The middle lies as far from the near corners as from the far ones, or on the far side. */
    const float middle =
        clampf((span * span + far_corner - near_corner) / (2.0f * span), 0.0f, span);
    const float square =
        fmaxf(middle * middle + near_corner, (span - middle) * (span - middle) + far_corner);
    const float radius = (sqrtf(square) + tile->normal_offset * far_wide) * BALL_SPARE_RATIO;
    /* The point of the axis at the near plane, where the three rows are 0. */
    MoTechVec3 at = motech_vec3_scale(ahead, -m[CELL_XT + 2u] / ahead_square);
    at = motech_vec3_add(at, motech_vec3_scale(right, -m[CELL_XT] / right_square));
    at = motech_vec3_add(at, motech_vec3_scale(up, -m[CELL_YT] / up_square));
    at = motech_vec3_add(at, motech_vec3_scale(forward, middle));
    tile->ball[0] = at.x;
    tile->ball[1] = at.y;
    tile->ball[2] = at.z;
    tile->ball_square = radius * radius;
    /* Until the game says what it draws, the whole tile counts. */
    tile->low[0] = at.x - radius;
    tile->low[1] = at.y - radius;
    tile->low[2] = at.z - radius;
    tile->high[0] = at.x + radius;
    tile->high[1] = at.y + radius;
    tile->high[2] = at.z + radius;
    tile->front = 0.0f;
    tile->drawn_from[0] = tile->drawn_from[1] = -1.0f;
    tile->drawn_to[0] = tile->drawn_to[1] = 1.0f;
}

/** Builds the tile of a placed pair. */
static MoTechShadowTile build_tile(const MoTechShadowRequest *r, const Pair *pair) {
    const MoTechLight *light = &r->lights[pair->light];
    const MoTechShadowCaster *caster = &r->casters[pair->caster];
    const MoTechShadowBudget *b = &r->budget;
    bool lamp = light->type != MOTECH_LIGHT_DIRECTIONAL;
    uint32_t pixels = pair->side * b->tile_side_min;
    float side = (float)pixels;
    float border = side / (float)(pixels - 2u * BORDER_TEXELS);
    TileView v = lamp ? lamp_view(light, caster, border, b->throw_length)
                      : sun_view(light, caster, border, side, b->throw_length);
    float texel = 2.0f * v.half / side; /* at a distance of 1 for a lamp */
    float span = v.far_plane - v.near_plane;
    float middle = v.middle;
    /* Clip depth for each world unit at the caster. */
    float slope = lamp ? v.far_plane * v.near_plane / (span * middle * middle) : 1.0f / span;
    float reach = lamp ? b->throw_length / middle : b->throw_length;
    float width = lamp ? texel * middle : texel;
    float atlas = (float)b->atlas_side;
    MoTechShadowTile tile = {
        .offset = {(float)(pair->x * b->tile_side_min) / atlas,
                   (float)(pair->y * b->tile_side_min) / atlas},
        .scale = side / atlas,
        .strength = pair->strength,
        .depth_bias = DEPTH_BIAS_TEXELS * width * slope,
        .normal_offset = NORMAL_OFFSET_TEXELS * texel,
        .near_plane = v.near_plane,
        .far_plane = v.far_plane,
        .light = (float)pair->light,
        .caster = (float)caster->id,
        .softness = clampf(light->source_radius * reach / width, 1.0f, MAX_SOFTNESS_TEXELS),
        .throw_length = b->throw_length};
    put_matrix(tile.world_to_clip, &v, lamp);
    put_ball(&tile);
    return tile;
}

int motech_shadow_tile_end(MoTechShadowTile *tile, float end, float fade) {
    const bool ends = isfinite(end) && end > 0.0f;
    const bool fades = isfinite(fade) && fade > 0.0f;
    if (!tile || !ends || !fades) {
        return MOTECH_ERR_INVALID;
    }
    if (tile_of_lamp(tile)) {
        return MOTECH_ERR_INVALID;
    }
    const float scale = tile->far_plane / end;
    for (size_t column = 0; column < MAT4_SIDE_CELLS; column++) {
        tile->world_to_clip[column * MAT4_SIDE_CELLS + 2u] *= scale;
    }
    tile->depth_bias *= scale;
    tile->far_plane = end;
    tile->throw_length = fade / FADE_RATIO;
    put_ball(tile);
    return MOTECH_OK;
}

/** What a tile sees of a box, and the box around the shade behind it. */
typedef struct Drawn {
    float from[2], to[2]; /* clip x and y over w */
    float front;          /* the least clip depth */
    MoTechVec3 low, high;
} Drawn;

/** Widens a box to hold a point. */
static void hold_point(Drawn *d, MoTechVec3 at) {
    d->low = motech_vec3_min(d->low, at);
    d->high = motech_vec3_max(d->high, at);
}

/** Adds one corner of the box and the end of its shade to what a tile sees. False for a corner that
 * the lamp does not look at. */
static bool see_corner(const MoTechShadowTile *tile, MoTechVec3 at, Drawn *d) {
    const float *m = tile->world_to_clip;
    const MoTechVec3 ahead = tile_axis(tile, 2);
    const float w = motech_vec3_dot(tile_axis(tile, MAT4_SIDE_CELLS - 1u), at) + m[MAT4_CELLS - 1u];
    if (!(w > 0.0f)) {
        return false;
    }
    const float depth = (motech_vec3_dot(ahead, at) + m[CELL_XT + 2u]) / w;
    for (size_t axis = 0; axis < 2u; axis++) {
        const float seen = (motech_vec3_dot(tile_axis(tile, axis), at) + m[CELL_XT + axis]) / w;
        d->from[axis] = fminf(d->from[axis], seen);
        d->to[axis] = fmaxf(d->to[axis], seen);
    }
    d->front = fminf(d->front, depth);
    hold_point(d, at);
    /* The light of a sun goes ahead. That of a lamp goes on from the lamp, which is the middle of
     * the ball less the way to it. */
    MoTechVec3 way;
    float more;
    if (tile_of_lamp(tile)) {
        const MoTechVec3 forward = tile_axis(tile, MAT4_SIDE_CELLS - 1u);
        const MoTechVec3 middle = motech_vec3(tile->ball[0], tile->ball[1], tile->ball[2]);
        const float deep = motech_vec3_dot(forward, middle) + m[MAT4_CELLS - 1u];
        way = motech_vec3_sub(at, motech_vec3_sub(middle, motech_vec3_scale(forward, deep)));
        more = tile->far_plane / w - 1.0f;
    } else {
        way = motech_vec3_scale(ahead, 1.0f / motech_vec3_dot(ahead, ahead));
        more = 1.0f - depth;
    }
    hold_point(d, motech_vec3_add(at, motech_vec3_scale(way, fmaxf(more, 0.0f))));
    return true;
}

/** Sees all corners of a box from a tile. False when the lamp does not look at one. */
static bool see_box(const MoTechShadowTile *tile, MoTechVec3 low, MoTechVec3 high, Drawn *d) {
    bool seen = true;
    for (uint32_t i = 0; i < BOX_CORNERS && seen; i++) {
        MoTechVec3 at = low;
        if ((i & HIGH_X) != 0) {
            at.x = high.x;
        }
        if ((i & HIGH_Y) != 0) {
            at.y = high.y;
        }
        if ((i & HIGH_Z) != 0) {
            at.z = high.z;
        }
        seen = see_corner(tile, at, d);
    }
    return seen;
}

/** Fits the bounds of a tile to what it sees, with room for the taps and the step along a normal.
 */
static void put_drawn(MoTechShadowTile *tile, const Drawn *d) {
    /* The normal offset is a fixed count of texels, so it tells how wide a texel is. */
    const float texel = tile->normal_offset / NORMAL_OFFSET_TEXELS;
    const float half = 1.0f / motech_vec3_length(tile_axis(tile, 0));
    const float edge = (tile->softness + EDGE_SPARE_TEXELS) * texel;
    const float wide = tile_of_lamp(tile) ? tile->far_plane : 1.0f;
    const float around = (edge + tile->normal_offset) * wide * BALL_SPARE_RATIO;
    for (size_t axis = 0; axis < 2u; axis++) {
        tile->drawn_from[axis] = fmaxf(d->from[axis] - edge / half, -1.0f);
        tile->drawn_to[axis] = fminf(d->to[axis] + edge / half, 1.0f);
    }
    tile->front = fmaxf(d->front - FRONT_SPARE_DEPTH, 0.0f);
    tile->low[0] = d->low.x - around;
    tile->low[1] = d->low.y - around;
    tile->low[2] = d->low.z - around;
    tile->high[0] = d->high.x + around;
    tile->high[1] = d->high.y + around;
    tile->high[2] = d->high.z + around;
}

int motech_shadow_tile_drawn(MoTechShadowTile *tile, MoTechVec3 low, MoTechVec3 high) {
    const bool finite = finite3(low) && finite3(high);
    const bool upright = low.x <= high.x && low.y <= high.y && low.z <= high.z;
    if (!tile || !finite || !upright) {
        return MOTECH_ERR_INVALID;
    }
    Drawn d = {.from = {1.0f, 1.0f}, .to = {-1.0f, -1.0f}, .front = 1.0f, .low = low, .high = high};
    if (see_box(tile, low, high, &d)) {
        put_drawn(tile, &d);
    }
    return MOTECH_OK;
}

int motech_shadow_plan(const MoTechShadowRequest *request, MoTechShadowPlan *out) {
    if (!request || !out) {
        return MOTECH_ERR_INVALID;
    }
    if (!budget_valid(&request->budget) || !arrays_valid(request) || !contents_valid(request)) {
        return MOTECH_ERR_INVALID;
    }
    Selection s = {.limit = request->budget.tile_count};
    select_pairs(request, &s);
    size_pairs(&request->budget, &s);
    place_pairs(&request->budget, &s);
    sort_pairs(&s);
    *out = (MoTechShadowPlan){.tile_count = s.count, .left_out = s.left_out};
    for (uint32_t i = 0; i < s.count; i++) {
        out->tiles[i] = build_tile(request, &s.pair[i]);
    }
    return MOTECH_OK;
}

/** Multiplies one row of a column major matrix with a point. */
static float row_dot(const float m[MAT4_CELLS], size_t row, MoTechVec3 p) {
    return m[row] * p.x + m[MAT4_SIDE_CELLS + row] * p.y + m[2u * MAT4_SIDE_CELLS + row] * p.z +
           m[CELL_XT + row];
}

uint32_t motech_shadow_atlas_rows(const MoTechShadowTile *tiles, uint32_t tile_count,
                                  uint32_t atlas_side) {
    if (tile_count == 0) {
        return 0;
    }
    float end = 0.0f;
    for (uint32_t i = 0; i < tile_count; i++) {
        end = fmaxf(end, tiles[i].offset[1] + tiles[i].scale);
    }
    uint32_t rows = atlas_side;
    while (rows > 1 && (float)(rows / 2u) >= end * (float)atlas_side) {
        rows /= 2u;
    }
    return rows;
}

bool motech_shadow_project(const MoTechShadowTile *tile, MoTechVec3 position, MoTechVec3 normal,
                           MoTechVec3 *out) {
    const size_t w_row = MAT4_SIDE_CELLS - 1u;
    if (!tile || !out) {
        return false;
    }
    const float *m = tile->world_to_clip;
    float w = row_dot(m, w_row, position);
    if (!(w > 0.0f)) {
        return false;
    }
    MoTechVec3 p = motech_vec3_add(position, motech_vec3_scale(normal, tile->normal_offset * w));
    w = row_dot(m, w_row, p);
    if (!(w > 0.0f)) {
        return false;
    }
    MoTechVec3 ndc = {row_dot(m, 0, p) / w, row_dot(m, 1, p) / w, row_dot(m, 2, p) / w};
    bool beside = !(fabsf(ndc.x) < 1.0f) || !(fabsf(ndc.y) < 1.0f);
    bool past = !(ndc.z > 0.0f) || !(ndc.z < 1.0f);
    if (beside || past) {
        return false;
    }
    *out = (MoTechVec3){(ndc.x * 0.5f + 0.5f) * tile->scale + tile->offset[0],
                        (ndc.y * -0.5f + 0.5f) * tile->scale + tile->offset[1],
                        ndc.z - tile->depth_bias};
    return true;
}

/** True for a falloff of a constant alone, which lights every distance alike up to the range. */
static bool constant_falloff(const MoTechAttenuation *a) {
    return a->constant > 0.0f && !(a->linear > 0.0f) && !(a->quadratic > 0.0f);
}

/** True for a light whose falloff the rows can hold. */
static bool packable(const MoTechLight *light) {
    const MoTechAttenuation *a = &light->attenuation;
    if (light->type == MOTECH_LIGHT_DIRECTIONAL) {
        return true;
    }
    bool ranged = light->type != MOTECH_LIGHT_AREA && a->range > 0.0f;
    bool squared = !(a->constant > 0.0f) && !(a->linear > 0.0f) && a->quadratic == 1.0f;
    bool held = squared || constant_falloff(a);
    return ranged && held;
}

/** The radiance of a light with the weights of the level. An effect light takes none. */
static MoTechVec3 weighed_radiance(const MoTechLight *light, const MoTechLevelLight *level) {
    MoTechVec3 base = motech_vec3_scale(light->color, light->intensity);
    if (!level || (light->flags & MOTECH_LIGHT_EFFECT) != 0) {
        return base;
    }
    bool sun = light->type == MOTECH_LIGHT_DIRECTIONAL;
    return motech_light_style_weigh(&level->style,
                                    sun ? MOTECH_LIGHT_PART_SUNS : MOTECH_LIGHT_PART_LAMPS, base);
}

/** True when a light, its number, its level and the plan can be packed together. */
static bool pack_valid(const MoTechLight *light, uint32_t index, const MoTechLevelLight *level,
                       const MoTechShadowPlan *plan) {
    bool lit = motech_light_valid(light) && (light->flags & MOTECH_LIGHT_DISABLED) == 0;
    if (!lit || !plan) {
        return false;
    }
    bool fits = plan->tile_count <= MOTECH_SHADOW_MAX_TILES && index <= MOTECH_SHADOW_MAX_ID;
    bool levelled = !level || motech_level_light_valid(level);
    return fits && levelled;
}

/** The tiles of a plan that come before those of light number `index`, counted on from `count`. */
static uint32_t tiles_before(const MoTechShadowPlan *plan, uint32_t index, uint32_t count) {
    while (count < plan->tile_count && plan->tiles[count].light < (float)index) {
        count++;
    }
    return count;
}

int motech_light_pack(const MoTechLight *light, uint32_t index,
                      MOTECH_NULLABLE(const MoTechLevelLight *) level, const MoTechShadowPlan *plan,
                      MoTechLightRow *out) {
    if (!out || !pack_valid(light, index, level, plan)) {
        return MOTECH_ERR_INVALID;
    }
    if (!packable(light)) {
        return MOTECH_ERR_UNSUPPORTED;
    }
    uint32_t first = tiles_before(plan, index, 0);
    uint32_t end = tiles_before(plan, index + 1u, first);
    bool sun = light->type == MOTECH_LIGHT_DIRECTIONAL;
    bool spot = light->type == MOTECH_LIGHT_SPOT;
    MoTechVec3 radiance = weighed_radiance(light, level);
    uint32_t marks = light->flags & ~(uint32_t)MOTECH_LIGHT_ROW_CONSTANT_FALLOFF;
    if (!sun && constant_falloff(&light->attenuation)) {
        float divisor = fmaxf(light->attenuation.constant, MIN_ATTENUATION_DENOM);
        radiance = motech_vec3_scale(radiance, 1.0f / divisor);
        marks |= (uint32_t)MOTECH_LIGHT_ROW_CONSTANT_FALLOFF;
    }
    MoTechVec3 aim = light->type == MOTECH_LIGHT_POINT ? motech_vec3(0.0f, 0.0f, 0.0f)
                                                       : motech_vec3_normalize(light->direction);
    float outer_cosine = spot ? cosf(light->outer_cone) : NO_CONE_COSINE;
    float inner_cosine = spot ? cosf(light->inner_cone) : NO_CONE_COSINE;
    *out = (MoTechLightRow){.position = {light->position.x, light->position.y, light->position.z},
                            .inverse_range = sun ? 0.0f : 1.0f / light->attenuation.range,
                            .radiance = {radiance.x, radiance.y, radiance.z},
                            .source_radius = light->source_radius,
                            .direction = {aim.x, aim.y, aim.z},
                            .outer_cosine = outer_cosine,
                            .inner_cosine = inner_cosine,
                            .first_tile = (float)first,
                            .tile_count = (float)(end - first),
                            .flags = (float)marks};
    return MOTECH_OK;
}
