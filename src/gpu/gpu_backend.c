#include "motech/gpu_backend.h"

#include <float.h>
#include <math.h>
#include <string.h>

#include "internal.h"
#include "motech/orientation.h"

/** The corners of the two triangles of a quad. */
enum { CORNERS_PER_QUAD = MOTECH_GPU_TURN_CORNERS };

/** The steps of a pixel to which drivers round a corner. */
constexpr double CORNER_STEPS = 256.0;

float motech_gpu_field_range(const MoTechGpuShow *show, const MoTechGpuOverlayRun *run,
                             const MoTechGpuSurface *texture, const MoTechGpuOverlayQuad *quad) {
    if (!texture || run->field_spread <= 0.0f) {
        return 0.0f;
    }
    float width = quad->width * ((float)show->dest.width / (float)show->design_width);
    float height = quad->height * ((float)show->dest.height / (float)show->design_height);
    float step_x = fabsf(quad->u1 - quad->u0) * (float)texture->width / width;
    float step_y = fabsf(quad->v1 - quad->v0) * (float)texture->height / height;
    float range = fmaxf(1.0f, 2.0f * run->field_spread / fmaxf(step_x, step_y));
    return fminf(range, FLT_MAX); /* a quad over one point of the texture has no step */
}

/** Rounds a place in pixels to the steps of a driver, inside the range of a float. */
static float corner_place(double at) {
    double stepped = floor(at * CORNER_STEPS + 0.5) / CORNER_STEPS;
    return (float)fmin(fmax(stepped, -(double)FLT_MAX), (double)FLT_MAX);
}

MoTechGpuPlace motech_gpu_place(const MoTechGpuShow *show, const MoTechGpuOverlayVertex *vertex,
                                int32_t left, int32_t top) {
    double scale_x = (double)show->dest.width / show->design_width;
    double scale_y = (double)show->dest.height / show->design_height;
    double x = show->dest.x + (double)vertex->x * scale_x;
    double y = show->dest.y + (double)vertex->y * scale_y;
    return (MoTechGpuPlace){corner_place(x - left), corner_place(y - top)};
}

/** One side of a quad on one axis: the pixel edges it covers and the texture places at them. */
typedef struct Span {
    float low, high, from, to;
} Span;

/**
 * The pixels from 0 to `side` whose centers lie in a quad from `start` on, as the software device
 * picks them. A driver snaps a corner to its own grid, so it gets whole pixel edges, which no
 * center lies near, with the texture places that belong to them.
 */
static Span span_of(float start, float length, float from, float to, int32_t side) {
    float low = fminf(fmaxf(ceilf(start - 0.5f), 0.0f), (float)side);
    float high = fminf(fmaxf(ceilf(start + length - 0.5f), 0.0f), (float)side);
    if (!(high > low)) {
        return (Span){0.0f, 0.0f, from, from}; /* covers no center, so nothing is drawn */
    }
    return (Span){low, high, from + (low - start) / length * (to - from),
                  from + (high - start) / length * (to - from)};
}

/** Writes the two triangles of a quad placed over dest, limited to the output. */
static void place_quad(const MoTechGpuFrame *f, const MoTechGpuOverlayQuad *q, float range,
                       MoTechGpuCorner out[CORNERS_PER_QUAD]) {
    static const uint8_t right[CORNERS_PER_QUAD] = {0, 1, 1, 0, 1, 0};
    static const uint8_t below[CORNERS_PER_QUAD] = {0, 0, 1, 0, 1, 1};
    const MoTechGpuShow *show = f->show;
    float scale_x = (float)show->dest.width / (float)show->design_width;
    float scale_y = (float)show->dest.height / (float)show->design_height;
    Span across =
        span_of((float)show->dest.x + q->x * scale_x, q->width * scale_x, q->u0, q->u1, f->width);
    Span down =
        span_of((float)show->dest.y + q->y * scale_y, q->height * scale_y, q->v0, q->v1, f->height);
    for (size_t i = 0; i < CORNERS_PER_QUAD; i++) {
        out[i].x = right[i] ? across.high : across.low;
        out[i].y = below[i] ? down.high : down.low;
        out[i].u = right[i] ? across.to : across.from;
        out[i].v = below[i] ? down.to : down.from;
        memcpy(out[i].color, q->color, sizeof out[i].color);
        out[i].range = range;
    }
}

void motech_gpu_turn_corners(const MoTechGpuFrame *f, bool bottom_up,
                             MoTechGpuCorner out[MOTECH_GPU_TURN_CORNERS]) {
    static const uint8_t right[CORNERS_PER_QUAD] = {0, 1, 1, 0, 1, 0};
    static const uint8_t below[CORNERS_PER_QUAD] = {0, 0, 1, 0, 1, 1};
    const MoTechOrientationPoint glass = {(float)f->glass_width, (float)f->glass_height};
    for (size_t i = 0; i < CORNERS_PER_QUAD; i++) {
        const float across = right[i] ? glass.x : 0.0f;
        const float down = below[i] ? glass.y : 0.0f;
        const MoTechOrientationPoint corner = {across, down};
        MoTechOrientationPoint upright = {0.0f, 0.0f};
        /* the core checked the turns and the sizes are positive, so this cannot fail */
        (void)motech_orientation_point(f->show->turns, glass, corner, &upright);
        float v = upright.y / (float)f->height;
        out[i] = (MoTechGpuCorner){.x = corner.x,
                                   .y = corner.y,
                                   .u = upright.x / (float)f->width,
                                   .v = bottom_up ? 1.0f - v : v,
                                   .color = {1.0f, 1.0f, 1.0f, 1.0f}};
    }
}

size_t motech_gpu_corner_count(const MoTechGpuOverlayRun *run) {
    constexpr size_t most = INT32_MAX;
    bool fits = run->quad_count <= most / CORNERS_PER_QUAD &&
                run->index_count <= most - run->quad_count * CORNERS_PER_QUAD;
    return fits ? run->quad_count * CORNERS_PER_QUAD + run->index_count : SIZE_MAX;
}

void motech_gpu_place_run(const MoTechGpuFrame *f, const MoTechGpuOverlayRun *run,
                          const MoTechGpuSurface *texture, MoTechGpuCorner *out) {
    for (size_t i = 0; run->quads && i < run->quad_count; i++, out += CORNERS_PER_QUAD) {
        const MoTechGpuOverlayQuad *q = &run->quads[i];
        place_quad(f, q, motech_gpu_field_range(f->show, run, texture, q), out);
    }
    for (size_t i = 0; i < run->index_count; i++, out++) {
        const MoTechGpuOverlayVertex *v = &run->vertices[run->indices[i]];
        MoTechGpuPlace at = motech_gpu_place(f->show, v, 0, 0);
        *out = (MoTechGpuCorner){.x = at.x, .y = at.y, .u = v->u, .v = v->v};
        memcpy(out->color, v->color, sizeof out->color);
    }
}
