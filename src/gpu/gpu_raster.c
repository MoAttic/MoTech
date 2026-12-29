#include <float.h>
#include <math.h>
#include <string.h>

#include "raster.h"

/**
 * @module The triangle rasterizer of the software GPU device. Two triangles that share an edge MUST
 * NOT cover the same pixel along it.
 */

/*
 * The triangle rasterizer of the software device. Positions and edges are doubles, so pixels far
 * from the origin keep their place. Colors and texture math are floats, as in the shaders.
 *
 * A row of a triangle is one span, since each edge changes its sign once along the row. The pixels
 * of a span are placed and interpolated in blocks of lanes. A triangle that is no wider than a step
 * needs no span: the weights of its corners tell which lanes it covers. A pixel picks the level of
 * a texture by the step to its right and its lower neighbor, but most triangles show one level,
 * which their corners tell. The depth test runs before the shading, because a pixel that fails it
 * leaves no trace whatever its color is. Every pixel is computed from its own center alone, so a
 * draw may be split into rows that different threads draw.
 */

constexpr size_t CORNERS = MOTECH_GPU_TRIANGLE_VERTICES;
constexpr double ROW_MARGIN = 1.0 / 1024.0; /* pixels, far above the rounding of a placed vertex */
constexpr double SMALL_SIDE = 64.0;         /* pixels */
constexpr double THINNEST = 0x1p20;         /* the box of a triangle over its area */
constexpr double LEAST_Q = 0x1p-20;         /* far above the q that counts as 0 */

/** A corner in target pixels with its attributes divided by w. */
typedef struct Corner {
    const MoTechGpuVertex *vertex;
    double x, y, depth, inv_w;
    double attr[ATTRIBUTES];
} Corner;

/** An edge walked from its lower end, so two triangles that share it read opposite values. Its
 * direction is turned so the inner side is positive. */
typedef struct Edge {
    double x, y, dx, dy;
    double slant; /* columns a row, set for a triangle that is cut into spans */
    double
        past; /* a center inside lies above it: 0, or just less for an edge that owns its centers */
} Edge;

/** One triangle with what its pixels share. */
typedef struct Triangle {
    const Draw *draw;
    Corner corner[CORNERS];
    Edge edge[CORNERS]; /* edge i lies opposite corner i */
    double inv_area;
    uint32_t varied;  /* the used attributes that differ between the corners */
    uint32_t stepped; /* those of them that pick a level */
    bool constant;    /* the corners carry one value, shaded once into the colors of the lanes */
} Triangle;

/** Lanes of a row from a column on. */
typedef struct Block {
    int32_t column, row;
    int32_t covered; /* the lanes up to the end of the span or of the box */
} Block;

/* Triangle setup. */

/** Places a vertex in target pixels. */
static void place(const MoTechGpuRaster *job, const MoTechGpuVertex *v, Corner *out) {
    double x = (double)v->x;
    double y = (double)v->y;
    double depth = (double)v->z;
    double inv_w = 1.0;
    if (job->pipeline->space == MOTECH_GPU_SPACE_CLIP) {
        inv_w = 1.0 / (double)v->w;
        x = (x * inv_w * 0.5 + 0.5) * job->color->width;
        y = (0.5 - y * inv_w * 0.5) * job->color->height;
        depth = 1.0 - depth * inv_w;
    }
    out->vertex = v;
    out->x = x;
    out->y = y;
    out->depth = depth;
    out->inv_w = inv_w;
}

/** Divides the attributes of a placed corner by w. */
static void place_attributes(Corner *c) {
    const MoTechGpuVertex *v = c->vertex;
    const float raw[ATTRIBUTES] = {v->s, v->t, v->q, v->r, v->g, v->b, v->a, v->fog, v->u2, v->v2};
    for (size_t i = 0; i < ATTRIBUTES; i++) {
        c->attr[i] = (double)raw[i] * c->inv_w;
    }
}

/** True when all corners lie above or all lie below the rows of the box. It places no vertex, so
 * the many triangles outside the rows of one thread cost little. Those near a border may pass. */
static bool misses_rows(const Draw *d, const MoTechGpuVertex *v) {
    bool above = true;
    bool below = true;
    for (size_t k = 0; k < CORNERS; k++) {
        double y = (double)v[k].y;
        double w = (double)v[k].w;
        if (d->job->pipeline->space == MOTECH_GPU_SPACE_CLIP) {
            above = above && y > d->above * w;
            below = below && y < d->below * w;
        } else {
            above = above && y < d->above;
            below = below && y > d->below;
        }
    }
    return above || below;
}

/** Builds the edge from a to b of a triangle of positive area. */
static Edge edge_between(const Corner *a, const Corner *b) {
    bool upright = a->x == b->x && a->y <= b->y;
    bool forward = a->x < b->x || upright;
    const Corner *from = forward ? a : b;
    const Corner *to = forward ? b : a;
    double dx = b->x - a->x;
    double dy = b->y - a->y;
    bool top = dy == 0.0 && dx > 0.0;
    double sign = forward ? 1.0 : -1.0;
    double run = to->x - from->x;
    double rise = to->y - from->y;
    bool owns = dy < 0.0 || top;
    double past = owns ? -DBL_TRUE_MIN : 0.0;
    return (Edge){.x = from->x, .y = from->y, .dx = sign * run, .dy = sign * rise, .past = past};
}

/** The value of an edge at a point, positive on the inner side. */
static double edge_at(const Edge *e, double x, double y) {
    return e->dx * (y - e->y) - e->dy * (x - e->x);
}

/** True when two corners carry the same attributes at the same w. */
static bool same_attributes(const Corner *a, const Corner *b) {
    bool same = a->inv_w == b->inv_w;
    for (size_t i = 0; i < ATTRIBUTES; i++) {
        same = same && a->attr[i] == b->attr[i];
    }
    return same;
}

/** The bit of an attribute in a mask. */
static uint32_t bit_of(size_t attribute) {
    return (uint32_t)1 << attribute;
}

/** Computes the weights of the corners at the lanes from a column on. */
static void weigh(const Triangle *t, int32_t column, int32_t row, size_t count, Places *out) {
    const double y = row + 0.5;
    const double inv_area = t->inv_area;
    for (size_t k = 0; k < CORNERS; k++) {
        const Edge e = t->edge[k];
        double *restrict weight = out->weight[k];
        for (size_t i = 0; i < count; i++) {
            weight[i] = edge_at(&e, (double)column + (double)(int32_t)i + 0.5, y) * inv_area;
        }
    }
}

/** Marks the lanes up to the end of a block. */
static void mark_lanes(int32_t covered, size_t count, uint32_t *restrict hit) {
    for (size_t i = 0; i < count; i++) {
        hit[i] = (int32_t)i < covered ? ALL_BITS : 0;
    }
}

/** Drops the marked lanes whose weights do not lie inside every edge. True when one is left. */
static bool keep_covered(const Triangle *t, const Places *at, size_t count,
                         uint32_t *restrict hit) {
    const double past[CORNERS] = {t->edge[0].past, t->edge[1].past, t->edge[2].past};
    const double *restrict first = at->weight[0];
    const double *restrict second = at->weight[1];
    const double *restrict third = at->weight[2];
    uint32_t left = 0;
    for (size_t i = 0; i < count; i++) {
        uint32_t one = first[i] > past[0] ? ALL_BITS : 0;
        uint32_t two = second[i] > past[1] ? ALL_BITS : 0;
        uint32_t three = third[i] > past[2] ? ALL_BITS : 0;
        hit[i] &= one & two & three;
        left |= hit[i];
    }
    return left != 0;
}

/** Computes what undoes the division by w at weighed lanes, inside the triangle or beside it. */
static void scale_lanes(const Triangle *t, size_t count, Places *at) {
    const double inv_w[CORNERS] = {t->corner[0].inv_w, t->corner[1].inv_w, t->corner[2].inv_w};
    const double *restrict first = at->weight[0];
    const double *restrict second = at->weight[1];
    const double *restrict third = at->weight[2];
    double *restrict scale = at->scale;
    for (size_t i = 0; i < count; i++) {
        double sum = 0.0 + first[i] * inv_w[0] + second[i] * inv_w[1] + third[i] * inv_w[2];
        double inverse = 1.0 / sum;
        scale[i] = sum != 0.0 ? inverse : 0.0;
    }
}

/** Interpolates one attribute at scaled lanes. */
static void interpolate(const double from[CORNERS], const Places *at, size_t count,
                        float *restrict out) {
    const double a = from[0];
    const double b = from[1];
    const double c = from[2];
    const double *restrict first = at->weight[0];
    const double *restrict second = at->weight[1];
    const double *restrict third = at->weight[2];
    const double *restrict scale = at->scale;
    for (size_t i = 0; i < count; i++) {
        out[i] = (float)((first[i] * a + second[i] * b + third[i] * c) * scale[i]);
    }
}

/** Interpolates the attributes of a mask at scaled lanes. */
static void interpolate_all(const Triangle *t, uint32_t mask, const Places *at, size_t count,
                            float out[ATTRIBUTES][PLACES]) {
    const Corner *c = t->corner;
    for (size_t a = 0; a < ATTRIBUTES; a++) {
        if ((mask & bit_of(a)) != 0) {
            const double from[CORNERS] = {c[0].attr[a], c[1].attr[a], c[2].attr[a]};
            interpolate(from, at, count, out[a]);
        }
    }
}

/** Interpolates the stepped attributes at the right neighbor of the last lane. */
static void interpolate_right(const Triangle *t, const Block *b, Lanes *lanes) {
    const Corner *c = t->corner;
    double x = (double)b->column + (double)(int32_t)lanes->count + 0.5;
    double weight[CORNERS];
    double sum = 0.0;
    for (size_t k = 0; k < CORNERS; k++) {
        weight[k] = edge_at(&t->edge[k], x, b->row + 0.5) * t->inv_area;
        sum += weight[k] * c[k].inv_w;
    }
    double scale = sum != 0.0 ? 1.0 / sum : 0.0;
    for (size_t a = 0; a < ATTRIBUTES; a++) {
        if ((t->stepped & bit_of(a)) != 0) {
            double part =
                weight[0] * c[0].attr[a] + weight[1] * c[1].attr[a] + weight[2] * c[2].attr[a];
            lanes->value[a][lanes->count] = (float)(part * scale);
        }
    }
}

/** Interpolates all that varies at the weighed lanes of a block, and the stepped attributes one row
 * down. */
static void interpolate_block(const Triangle *t, const Block *b, Lanes *lanes) {
    const size_t count = lanes->count;
    Places *place = &lanes->place;
    scale_lanes(t, count, place);
    interpolate_all(t, t->varied, place, count, lanes->value);
    if (t->stepped != 0) {
        interpolate_right(t, b, lanes);
        weigh(t, b->column, b->row + 1, count, place);
        scale_lanes(t, count, place);
        interpolate_all(t, t->stepped, place, count, lanes->below);
    }
}

/* Pixels. */

/** Interpolates the depths of the lanes and drops those out of range. */
static void place_depths(const Triangle *t, const Places *at, size_t count, float *restrict depth,
                         uint32_t *restrict hit) {
    const double from[CORNERS] = {t->corner[0].depth, t->corner[1].depth, t->corner[2].depth};
    const double *restrict first = at->weight[0];
    const double *restrict second = at->weight[1];
    const double *restrict third = at->weight[2];
    for (size_t i = 0; i < count; i++) {
        depth[i] = (float)(0.0 + first[i] * from[0] + second[i] * from[1] + third[i] * from[2]);
    }
    for (size_t i = 0; i < count; i++) {
        uint32_t above = depth[i] >= 0.0f ? ALL_BITS : 0;
        uint32_t below = depth[i] <= 1.0f ? ALL_BITS : 0;
        hit[i] &= above & below;
    }
}

/** Draws the marked lanes of a block over a spot. */
static void draw_lanes(const Triangle *t, const Block *b, Lanes *lanes, Spot spot) {
    const Draw *d = t->draw;
    const float *stored = d->job->pipeline->depth_test ? spot.depth : lanes->depth;
    place_depths(t, &lanes->place, lanes->count, lanes->depth, lanes->hit);
    if (!motech_gpu_compare(&d->depth_order, lanes->depth, stored, lanes->count, lanes->hit)) {
        return;
    }
    if (!t->constant) {
        interpolate_block(t, b, lanes);
        if (!motech_gpu_shade(d, lanes)) {
            return;
        }
    }
    motech_gpu_store(d, lanes, spot);
}

/** Draws the marked lanes of a block. At the end of a row the lanes past it get pixels of their
 * own, since the next row may belong to another thread. */
static void draw_block(const Triangle *t, const Block *b, Lanes *lanes) {
    const MoTechGpuRaster *job = t->draw->job;
    size_t width = (size_t)job->color->width;
    size_t at = (size_t)b->row * width + (size_t)b->column;
    size_t rest = width - (size_t)b->column;
    Spot spot = {job->color->color + at, job->depth ? job->depth->depth + at : nullptr};
    if (rest >= lanes->count) {
        draw_lanes(t, b, lanes, spot);
        return;
    }
    Spot end = {lanes->end_color, lanes->end_depth};
    memcpy(end.color, spot.color, rest * sizeof *end.color);
    if (spot.depth) {
        memcpy(end.depth, spot.depth, rest * sizeof *end.depth);
    }
    draw_lanes(t, b, lanes, end);
    memcpy(spot.color, end.color, rest * sizeof *end.color);
    if (spot.depth) {
        memcpy(spot.depth, end.depth, rest * sizeof *end.depth);
    }
}

/** Draws the pixels of a span. */
static void draw_span(const Triangle *t, Lanes *lanes, int32_t row, int32_t first, int32_t last) {
    Block block = {.column = first, .row = row};
    while (block.column < last) {
        block.covered = last - block.column;
        size_t steps = ((size_t)block.covered + STEP - 1) / STEP * STEP;
        lanes->count = steps < MOST_LANES ? steps : MOST_LANES;
        weigh(t, block.column, row, lanes->count, &lanes->place);
        mark_lanes(block.covered, lanes->count, lanes->hit);
        draw_block(t, &block, lanes);
        block.column += (int32_t)lanes->count;
    }
}

/** Limits a position in pixels to the range from low to high, which is not negative, and rounds it
 * down. */
static int32_t to_pixel(double at, int32_t low, int32_t high) {
    if (!(at > low)) {
        return low;
    }
    return at < high ? (int32_t)at : high;
}

/** The pixels of a target that a scissor leaves, as the first one and one past the last. */
static MoTechGpuRect scissored(const MoTechGpuSurface *target, MoTechGpuRect s) {
    MoTechGpuRect box = {0, 0, target->width, target->height};
    if (s.width == 0 || s.height == 0) {
        return box;
    }
    int64_t right = (int64_t)s.x + s.width;
    int64_t bottom = (int64_t)s.y + s.height;
    box.x = s.x > 0 ? s.x : 0;
    box.y = s.y > 0 ? s.y : 0;
    box.width = right < box.width ? (int32_t)right : box.width;
    box.height = bottom < box.height ? (int32_t)bottom : box.height;
    return box;
}

/** True when an edge has the center of a pixel on its inner side or owns it. */
static bool covers(const Edge *e, int32_t column, double y) {
    return edge_at(e, column + 0.5, y) > e->past;
}

/** The columns from first to one before last. */
typedef struct Span {
    int32_t first, last;
} Span;

/** Cuts a span to the columns that an edge covers. The value of an edge never turns back along a
 * row, rounded or not, so the crossing only needs a guess that is then moved to the exact pixel. */
static Span cut_span(Span s, const Edge *e, double y) {
    if (e->dy == 0.0) {
        return covers(e, s.first, y) ? s : (Span){s.first, s.first};
    }
    int32_t guess = to_pixel(e->x + e->slant * (y - e->y) + 0.5, s.first, s.last);
    if (e->dy < 0.0) {
        while (guess > s.first && covers(e, guess - 1, y)) {
            guess--;
        }
        while (guess < s.last && !covers(e, guess, y)) {
            guess++;
        }
        return (Span){guess, s.last};
    }
    while (guess < s.last && covers(e, guess, y)) {
        guess++;
    }
    while (guess > s.first && !covers(e, guess - 1, y)) {
        guess--;
    }
    return (Span){s.first, guess};
}

/** Draws the rows of a triangle inside a box of pixels. */
static void draw_rows(const Triangle *t, Lanes *lanes, MoTechGpuRect box) {
    for (int32_t row = box.y; row < box.height; row++) {
        Span span = {box.x, box.width};
        for (size_t k = 0; k < CORNERS && span.first < span.last; k++) {
            span = cut_span(span, &t->edge[k], row + 0.5);
        }
        draw_span(t, lanes, row, span.first, span.last);
    }
}

/** Lists the attributes that have one value at all corners. */
static uint32_t flat_attributes(const Corner c[CORNERS], const float raw[ATTRIBUTES]) {
    uint32_t flat = 0;
    for (size_t a = 0; a < ATTRIBUTES; a++) {
        double one = (double)raw[a];
        bool same = c[0].attr[a] == one * c[0].inv_w && c[1].attr[a] == one * c[1].inv_w &&
                    c[2].attr[a] == one * c[2].inv_w;
        flat |= same ? bit_of(a) : 0;
    }
    return flat;
}

/** The plane of an attribute or of 1 / w over a triangle. */
static Plane plane_of(const Triangle *t, double a, double b, double c) {
    const Edge *e = t->edge;
    return (Plane){.at = {a, b, c},
                   .right = -(e[0].dy * a + e[1].dy * b + e[2].dy * c) * t->inv_area,
                   .down = (e[0].dx * a + e[1].dx * b + e[2].dx * c) * t->inv_area};
}

/** The plane of an attribute divided by w. */
static Plane attribute_plane(const Triangle *t, size_t attribute) {
    const Corner *c = t->corner;
    return plane_of(t, c[0].attr[attribute], c[1].attr[attribute], c[2].attr[attribute]);
}

/** Finds the one level that a triangle shows of a texture, or MIXED_LEVELS. */
static uint32_t level_of(const Triangle *t, const Texture *r, const Plane *w, bool plain_q) {
    if (r->level_count <= 1) {
        return 0;
    }
    if (t->constant) {
        return motech_gpu_flat_level(r);
    }
    Plane u = attribute_plane(t, r->u);
    Plane v = attribute_plane(t, r->v);
    if (!r->divided || plain_q) {
        return motech_gpu_one_level(r, &u, &v, w);
    }
    Plane q = attribute_plane(t, AT_Q);
    double least = fmin(q.at[0], fmin(q.at[1], q.at[2]));
    double most = fmax(w->at[0], fmax(w->at[1], w->at[2]));
    bool whole = motech_gpu_steady(&q) && least > most * LEAST_Q;
    return whole ? motech_gpu_one_level(r, &u, &v, &q) : MIXED_LEVELS;
}

/** Finds the levels of a triangle and drops the attributes that pick no level then. A thin triangle
 * rounds its weights too much to tell. */
static void settle_levels(Triangle *t, Lanes *lanes) {
    const Draw *d = t->draw;
    const Corner *c = t->corner;
    lanes->albedo_level = d->albedo.level_count > 1 ? MIXED_LEVELS : 0;
    lanes->light_level = d->lightmap.level_count > 1 ? MIXED_LEVELS : 0;
    if (d->stepped == 0) {
        return;
    }
    double wide = fmax(fabs(t->edge[0].dx), fmax(fabs(t->edge[1].dx), fabs(t->edge[2].dx)));
    double high = fmax(fabs(t->edge[0].dy), fmax(fabs(t->edge[1].dy), fabs(t->edge[2].dy)));
    Plane w = plane_of(t, c[0].inv_w, c[1].inv_w, c[2].inv_w);
    bool exact = (wide + 1.0) * (high + 1.0) * t->inv_area < THINNEST;
    bool steady = exact && motech_gpu_steady(&w);
    if (!steady && !t->constant) {
        return;
    }
    lanes->albedo_level = level_of(t, &d->albedo, &w, lanes->plain_q);
    lanes->light_level = level_of(t, &d->lightmap, &w, lanes->plain_q);
    if (lanes->albedo_level != MIXED_LEVELS) {
        t->stepped &= ~(bit_of(AT_S) | bit_of(AT_T) | bit_of(AT_Q));
    }
    if (lanes->light_level != MIXED_LEVELS) {
        t->stepped &= ~(bit_of(AT_U2) | bit_of(AT_V2));
    }
}

/** Fills in the attributes that are equal at all corners, and shades a triangle of one value once.
 * False when that leaves nothing to draw. */
static bool share_values(Triangle *t, Lanes *lanes) {
    const Corner *c = t->corner;
    const MoTechGpuVertex *v = c[0].vertex;
    for (size_t k = 0; k < CORNERS; k++) {
        place_attributes(&t->corner[k]);
    }
    const Draw *d = t->draw;
    const float raw[ATTRIBUTES] = {v->s, v->t, v->q, v->r, v->g, v->b, v->a, v->fog, v->u2, v->v2};
    uint32_t flat = flat_attributes(c, raw);
    lanes->plain_q = (flat & bit_of(AT_Q)) != 0 && raw[AT_Q] == 1.0f;
    uint32_t moving = lanes->plain_q ? d->stepped & ~bit_of(AT_Q) : d->stepped;
    t->constant = same_attributes(&c[0], &c[1]) && same_attributes(&c[0], &c[2]);
    uint32_t settled = t->constant ? ALL_BITS : flat & ~moving;
    t->varied = d->used & ~settled;
    t->stepped = d->stepped & ~settled;
    for (size_t a = 0; a < ATTRIBUTES; a++) {
        if ((settled & bit_of(a)) == 0) {
            continue;
        }
        float value = t->constant ? (float)(c[0].attr[a] / c[0].inv_w) : raw[a];
        for (size_t i = 0; i < PLACES; i++) {
            lanes->value[a][i] = value;
        }
    }
    settle_levels(t, lanes);
    if (!t->constant) {
        return true;
    }
    lanes->count = MOST_LANES;
    mark_lanes((int32_t)MOST_LANES, MOST_LANES, lanes->hit);
    return motech_gpu_shade(d, lanes);
}

/** Draws the rows of a triangle that is no wider than a step, so each row is one block. Many such
 * triangles cover no center, so the values wait for the first lane. */
static void draw_narrow(Triangle *t, Lanes *lanes, MoTechGpuRect box) {
    Block block = {.column = box.x, .covered = box.width - box.x};
    bool shared = false;
    for (block.row = box.y; block.row < box.height; block.row++) {
        lanes->count = STEP;
        weigh(t, block.column, block.row, STEP, &lanes->place);
        mark_lanes(block.covered, STEP, lanes->hit);
        if (!keep_covered(t, &lanes->place, STEP, lanes->hit)) {
            continue;
        }
        if (!shared) {
            shared = true;
            if (!share_values(t, lanes)) {
                return;
            }
            lanes->count = STEP;
            mark_lanes(block.covered, STEP, lanes->hit);
            (void)keep_covered(t, &lanes->place, STEP, lanes->hit);
        }
        draw_block(t, &block, lanes);
    }
}

/** The pixels of a box whose centers may lie inside a triangle. A small triangle leaves out those
 * whose centers are outside its corners. A large one keeps every pixel it touches, since the edges
 * of a corner far away round more. */
static MoTechGpuRect box_of(const Corner c[CORNERS], MoTechGpuRect within) {
    double left = fmin(c[0].x, fmin(c[1].x, c[2].x));
    double right = fmax(c[0].x, fmax(c[1].x, c[2].x));
    double top = fmin(c[0].y, fmin(c[1].y, c[2].y));
    double bottom = fmax(c[0].y, fmax(c[1].y, c[2].y));
    bool small = right - left < SMALL_SIDE && bottom - top < SMALL_SIDE;
    double before = small ? 0.5 - ROW_MARGIN : 0.0;
    double after = small ? 0.5 + ROW_MARGIN : 1.0;
    return (MoTechGpuRect){.x = to_pixel(left + before, within.x, within.width),
                           .y = to_pixel(top + before, within.y, within.height),
                           .width = to_pixel(right + after, within.x, within.width),
                           .height = to_pixel(bottom + after, within.y, within.height)};
}

/** Draws one triangle. `t` is room that keeps nothing from one to the next but its draw. */
static void draw_triangle(Triangle *t, const MoTechGpuVertex *v, Lanes *lanes) {
    const Draw *d = t->draw;
    Corner *c = t->corner;
    for (size_t k = 0; k < CORNERS; k++) {
        place(d->job, &v[k], &c[k]);
    }
    MoTechGpuRect box = box_of(c, d->box);
    if (box.x >= box.width || box.y >= box.height) {
        return;
    }
    Edge base = edge_between(&c[0], &c[1]);
    double area = edge_at(&base, c[2].x, c[2].y);
    if (!(fabs(area) > 0.0)) {
        return;
    }
    if (area < 0.0) {
        place(d->job, &v[2], &c[1]);
        place(d->job, &v[1], &c[2]);
    }
    t->inv_area = 1.0 / fabs(area);
    for (size_t k = 0; k < CORNERS; k++) {
        t->edge[k] = edge_between(&c[(k + 1) % CORNERS], &c[(k + 2) % CORNERS]);
    }
    if (box.width - box.x <= (int32_t)STEP) {
        draw_narrow(t, lanes, box);
        return;
    }
    for (size_t k = 0; k < CORNERS; k++) {
        Edge *e = &t->edge[k];
        e->slant = e->dy != 0.0 ? e->dx / e->dy : 0.0;
    }
    if (share_values(t, lanes)) {
        draw_rows(t, lanes, box);
    }
}

void motech_gpu_raster(const MoTechGpuRaster *job) {
    Draw d = {.job = job, .box = scissored(job->color, job->pipeline->scissor)};
    d.box.y = d.box.y > job->first_row ? d.box.y : job->first_row;
    d.box.height = d.box.height < job->last_row ? d.box.height : job->last_row;
    if (d.box.y >= d.box.height) {
        return;
    }
    d.above = d.box.y - ROW_MARGIN;
    d.below = d.box.height + ROW_MARGIN;
    if (job->pipeline->space == MOTECH_GPU_SPACE_CLIP) {
        d.above = 1.0 - 2.0 * d.above / job->color->height;
        d.below = 1.0 - 2.0 * d.below / job->color->height;
    }
    for (uint32_t channel = 0; channel < CHANNELS; channel++) {
        if (((job->pipeline->color_mask >> channel) & 1u) != 0) {
            d.write |= CHANNEL_MAX << (channel * CHANNEL_BITS);
        }
    }
    uint32_t first = 0;
    while (first < job->vertex_count && misses_rows(&d, &job->vertices[first])) {
        first += MOTECH_GPU_TRIANGLE_VERTICES;
    }
    if (first >= job->vertex_count) {
        return;
    }
    motech_gpu_shade_begin(&d);
    Lanes lanes = {.count = 0};
    Triangle triangle = {.draw = &d};
    for (uint32_t i = first; i < job->vertex_count; i += MOTECH_GPU_TRIANGLE_VERTICES) {
        if (!misses_rows(&d, &job->vertices[i])) {
            draw_triangle(&triangle, &job->vertices[i], &lanes);
        }
    }
}
