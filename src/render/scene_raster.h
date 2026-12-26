#ifndef MOTECH_RENDER_SCENE_RASTER_H
#define MOTECH_RENDER_SCENE_RASTER_H

#include <math.h>

#include "scene_const.h"

/* Which pixel centers a triangle on the screen covers. No game includes this file. */

/** A point on the screen in pixels. */
typedef struct ScreenPoint {
    float x, y;
} ScreenPoint;

/**
 * An edge, always walked from the lower endpoint to the higher one, with the sign of the real
 * direction. Two triangles that share an edge walk it in opposite directions, so they read exactly
 * opposite values at every pixel: no pixel on the edge is lost to rounding or drawn twice, however
 * far from the origin the edge lies.
 */
typedef struct RasterEdge {
    ScreenPoint from;
    float dx, dy, sign;
    bool owns; /* a pixel center on this edge belongs to this triangle */
} RasterEdge;

/** A triangle on the screen, ready to be asked pixel by pixel. */
typedef struct Raster {
    RasterEdge edge[CORNERS]; /* edge i lies opposite corner i */
    float inv_area;
} Raster;

/** Sets the edge from a to b up. */
static inline RasterEdge raster_edge(ScreenPoint a, ScreenPoint b) {
    bool upright = a.x == b.x && a.y <= b.y;
    bool forward = a.x < b.x || upright;
    ScreenPoint from = forward ? a : b;
    ScreenPoint to = forward ? b : a;
    return (RasterEdge){
        .from = from, .dx = to.x - from.x, .dy = to.y - from.y, .sign = forward ? 1.0f : -1.0f};
}

/** The edge function at a point in plain float math. */
static inline float raster_edge_at(const RasterEdge *e, float px, float py) {
    return e->sign * (e->dx * (py - e->from.y) - e->dy * (px - e->from.x));
}

/** Sets a triangle up and finds which edges it owns, false when it covers nothing. */
static inline bool raster_setup(const ScreenPoint sp[CORNERS], Raster *out) {
    RasterEdge base = raster_edge(sp[0], sp[1]);
    float area = raster_edge_at(&base, sp[2].x, sp[2].y);
    if (!(fabsf(area) > MIN_TRIANGLE_AREA_PIXELS2)) {
        return false;
    }
    out->inv_area = 1.0f / area;
    for (size_t i = 0; i < CORNERS; i++) {
        ScreenPoint a = sp[(i + 1) % CORNERS];
        ScreenPoint b = sp[(i + 2) % CORNERS];
        out->edge[i] = raster_edge(a, b);
        ScreenPoint start = area < 0.0f ? b : a;
        ScreenPoint end = area < 0.0f ? a : b;
        bool top = end.y == start.y && end.x > start.x;
        out->edge[i].owns = end.y < start.y || top;
    }
    return true;
}

/** Weighs a pixel center, false outside. A center on a shared edge belongs to one triangle. */
static inline bool raster_covers(const Raster *r, float px, float py, float w[CORNERS]) {
    for (size_t i = 0; i < CORNERS; i++) {
        w[i] = raster_edge_at(&r->edge[i], px, py) * r->inv_area;
        bool on_edge = w[i] == 0.0f && r->edge[i].owns;
        if (!(w[i] > 0.0f || on_edge)) {
            return false;
        }
    }
    return true;
}

#endif
