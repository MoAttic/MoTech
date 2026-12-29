#include <math.h>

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
 * of a span are placed and interpolated in lanes of a fixed count, which a compiler turns into
 * vector code. The depth test runs before the shading, because a pixel that fails it leaves no
 * trace whatever its color is. Every pixel is computed from its own center alone, so a draw may be
 * split into rows that different threads draw.
 */

constexpr uint32_t CHANNEL_MAX = 0xffu;
constexpr uint32_t CHANNEL_BITS = 8;
constexpr size_t CORNERS = MOTECH_GPU_TRIANGLE_VERTICES;
constexpr double ROW_MARGIN = 1.0 / 1024.0; /* pixels, far above the rounding of a placed vertex */

/** A corner in target pixels with its attributes divided by w. */
typedef struct Corner {
    double x, y, depth, inv_w;
    double attr[ATTRIBUTES];
} Corner;

/** An edge walked from its lower end, so two triangles that share it read opposite values. */
typedef struct Edge {
    double x, y, dx, dy, sign;
    bool owns; /* a top or a left edge covers the centers on it */
} Edge;

/** One triangle with what its pixels share. */
typedef struct Triangle {
    const Draw *draw;
    Corner corner[CORNERS];
    Edge edge[CORNERS]; /* edge i lies opposite corner i */
    double inv_area;
    uint32_t varied; /* the used attributes that differ between the corners */
    bool constant;   /* the corners carry one value, shaded once into `fragment` */
    Colors fragment;
} Triangle;

/* Triangle setup. */

/** Places a vertex in target pixels and divides its attributes by w. */
static Corner place(const MoTechGpuRaster *job, const MoTechGpuVertex *v) {
    Corner c = {.x = (double)v->x, .y = (double)v->y, .depth = (double)v->z, .inv_w = 1.0};
    if (job->pipeline->space == MOTECH_GPU_SPACE_CLIP) {
        c.inv_w = 1.0 / (double)v->w;
        c.x = (c.x * c.inv_w * 0.5 + 0.5) * job->color->width;
        c.y = (0.5 - c.y * c.inv_w * 0.5) * job->color->height;
        c.depth = 1.0 - c.depth * c.inv_w;
    }
    const float raw[ATTRIBUTES] = {v->s, v->t, v->q, v->r, v->g, v->b, v->a, v->fog, v->u2, v->v2};
    for (size_t i = 0; i < ATTRIBUTES; i++) {
        c.attr[i] = (double)raw[i] * c.inv_w;
    }
    return c;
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
    return (Edge){.x = from->x,
                  .y = from->y,
                  .dx = to->x - from->x,
                  .dy = to->y - from->y,
                  .sign = forward ? 1.0 : -1.0,
                  .owns = dy < 0.0 || top};
}

/** The value of an edge at a point, positive on the inner side. */
static double edge_at(const Edge *e, double x, double y) {
    return e->sign * (e->dx * (y - e->y) - e->dy * (x - e->x));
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

/** Computes the weights of the corners at neighbors from a column on. */
static void weigh(const Triangle *t, int32_t column, int32_t row, Places *out) {
    double y = row + 0.5;
    for (size_t k = 0; k < CORNERS; k++) {
        const Edge e = t->edge[k];
        double *weight = out->weight[k];
        for (size_t i = 0; i < PLACES; i++) {
            double x = (double)column + (double)(int32_t)i + 0.5;
            weight[i] = e.sign * (e.dx * (y - e.y) - e.dy * (x - e.x)) * t->inv_area;
        }
    }
}

/** Interpolates the attributes of a mask at weighed places, inside the triangle or beside it. */
static void interpolate(const Triangle *t, uint32_t mask, Places *at) {
    const Corner *c = t->corner;
    double scale[PLACES];
    for (size_t i = 0; i < PLACES; i++) {
        double sum = 0.0;
        for (size_t k = 0; k < CORNERS; k++) {
            sum += at->weight[k][i] * c[k].inv_w;
        }
        scale[i] = sum != 0.0 ? 1.0 / sum : 0.0;
    }
    for (size_t a = 0; a < ATTRIBUTES; a++) {
        if ((mask & bit_of(a)) == 0) {
            continue;
        }
        double from[CORNERS] = {c[0].attr[a], c[1].attr[a], c[2].attr[a]};
        float *value = at->value[a];
        for (size_t i = 0; i < PLACES; i++) {
            double sum = at->weight[0][i] * from[0] + at->weight[1][i] * from[1] +
                         at->weight[2][i] * from[2];
            value[i] = (float)(sum * scale[i]);
        }
    }
}

/* Pixels. */

/** Tests the depth of a fragment against the range and the stored depth. */
static bool depth_test(const MoTechGpuRaster *job, size_t at, float depth) {
    const MoTechGpuPipeline *p = job->pipeline;
    if (!(depth >= 0.0f && depth <= 1.0f)) {
        return false;
    }
    return !p->depth_test || motech_gpu_passes(p->depth_compare, depth, job->depth->depth[at]);
}

/** Interpolates the depths of the lanes and gives one bit for each that passes the test. */
static uint32_t test_depths(const Triangle *t, Lanes *lanes, size_t at, size_t count) {
    const Corner *c = t->corner;
    for (size_t i = 0; i < LANES; i++) {
        double depth = 0.0;
        for (size_t k = 0; k < CORNERS; k++) {
            depth += lanes->here.weight[k][i] * c[k].depth;
        }
        lanes->depth[i] = (float)depth;
    }
    uint32_t passed = 0;
    for (size_t i = 0; i < count; i++) {
        bool good = depth_test(t->draw->job, at + i, lanes->depth[i]);
        passed |= (uint32_t)good << i;
    }
    return passed;
}

/** Draws the pixels of a span. */
static void draw_span(const Triangle *t, Lanes *lanes, int32_t row, int32_t first, int32_t last) {
    const Draw *d = t->draw;
    size_t line = (size_t)row * (size_t)d->job->color->width;
    int32_t count = 0;
    for (int32_t column = first; column < last; column += count) {
        count = last - column < (int32_t)LANES ? last - column : (int32_t)LANES;
        size_t at = line + (size_t)column;
        weigh(t, column, row, &lanes->here);
        uint32_t passed = test_depths(t, lanes, at, (size_t)count);
        if (passed == 0) {
            continue;
        }
        if (t->constant) {
            motech_gpu_store(d, lanes->depth, &t->fragment, at, passed);
            continue;
        }
        interpolate(t, t->varied, &lanes->here);
        if (d->stepped != 0) {
            weigh(t, column, row + 1, &lanes->below);
            interpolate(t, d->stepped, &lanes->below);
        }
        Colors colors;
        passed = motech_gpu_shade(d, lanes, false, passed, &colors);
        motech_gpu_store(d, lanes->depth, &colors, at, passed);
    }
}

/** Limits a position in pixels to the range from low to high and rounds it down. */
static int32_t to_pixel(double at, int32_t low, int32_t high) {
    double whole = floor(at);
    if (!(whole > low)) {
        return low;
    }
    return whole < high ? (int32_t)whole : high;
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
    double at = edge_at(e, column + 0.5, y);
    bool on_edge = at == 0.0 && e->owns;
    return at > 0.0 || on_edge;
}

/** The columns from first to one before last. */
typedef struct Span {
    int32_t first, last;
} Span;

/** Cuts a span to the columns that an edge covers. The value of an edge never turns back along a
 * row, rounded or not, so the crossing only needs a guess that is then moved to the exact pixel. */
static Span cut_span(Span s, const Edge *e, double y) {
    double slope = e->sign * e->dy;
    if (slope == 0.0) {
        return covers(e, s.first, y) ? s : (Span){s.first, s.first};
    }
    int32_t guess = to_pixel(e->x + e->dx * (y - e->y) / e->dy + 0.5, s.first, s.last);
    if (slope < 0.0) {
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

/** Fills in the attributes that are equal at all corners, and shades a triangle of one value once.
 * False when that leaves nothing to draw. */
static bool share_values(Triangle *t, const MoTechGpuVertex *v, Lanes *lanes) {
    const Corner *c = t->corner;
    const uint32_t used = t->draw->used;
    const float raw[ATTRIBUTES] = {v->s, v->t, v->q, v->r, v->g, v->b, v->a, v->fog, v->u2, v->v2};
    t->constant = same_attributes(&c[0], &c[1]) && same_attributes(&c[0], &c[2]);
    t->varied = t->constant ? 0 : used;
    for (size_t a = 0; a < ATTRIBUTES; a++) {
        double one = (double)raw[a];
        bool flat = c[0].attr[a] == one * c[0].inv_w && c[1].attr[a] == one * c[1].inv_w &&
                    c[2].attr[a] == one * c[2].inv_w;
        bool stepped = (t->draw->stepped & bit_of(a)) != 0;
        bool settled = flat && !stepped;
        if (t->constant || settled) {
            t->varied &= ~bit_of(a);
            float value = t->constant ? (float)(c[0].attr[a] / c[0].inv_w) : raw[a];
            for (size_t i = 0; i < PLACES; i++) {
                lanes->here.value[a][i] = value;
            }
        }
    }
    return !t->constant || motech_gpu_shade(t->draw, lanes, true, ALL_LANES, &t->fragment) != 0;
}

/** Draws one triangle. */
static void draw_triangle(const Draw *d, const MoTechGpuVertex *v, Lanes *lanes) {
    Triangle t = {.draw = d};
    Corner *c = t.corner;
    for (size_t k = 0; k < CORNERS; k++) {
        c[k] = place(d->job, &v[k]);
    }
    Edge base = edge_between(&c[0], &c[1]);
    double area = edge_at(&base, c[2].x, c[2].y);
    if (!(fabs(area) > 0.0)) {
        return;
    }
    if (area < 0.0) {
        Corner other = c[1];
        c[1] = c[2];
        c[2] = other;
    }
    t.inv_area = 1.0 / fabs(area);
    for (size_t k = 0; k < CORNERS; k++) {
        t.edge[k] = edge_between(&c[(k + 1) % CORNERS], &c[(k + 2) % CORNERS]);
    }
    MoTechGpuRect box = d->box;
    box.x = to_pixel(fmin(c[0].x, fmin(c[1].x, c[2].x)), d->box.x, d->box.width);
    box.width = to_pixel(fmax(c[0].x, fmax(c[1].x, c[2].x)) + 1.0, d->box.x, d->box.width);
    box.y = to_pixel(fmin(c[0].y, fmin(c[1].y, c[2].y)), d->box.y, d->box.height);
    box.height = to_pixel(fmax(c[0].y, fmax(c[1].y, c[2].y)) + 1.0, d->box.y, d->box.height);
    if (box.x < box.width && box.y < box.height && share_values(&t, v, lanes)) {
        draw_rows(&t, lanes, box);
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
    Lanes lanes = {.depth = {0.0f}};
    for (uint32_t i = first; i < job->vertex_count; i += MOTECH_GPU_TRIANGLE_VERTICES) {
        if (!misses_rows(&d, &job->vertices[i])) {
            draw_triangle(&d, &job->vertices[i], &lanes);
        }
    }
}
