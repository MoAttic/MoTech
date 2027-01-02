#include "motech/viewport_cover.h"

#include <math.h>

/** The steps of a pixel on which a GPU places a vertex, and so the finest edge a cover tells. */
constexpr double EDGE_STEPS = 256.0;

/** The pixels a view covers along one axis, from the first up to the one past the last. */
typedef struct CoverSpan {
    double from, to;
} CoverSpan;

/** The first pixel whose center does not lie before an edge. */
static double pixel_at_edge(double edge) {
    return ceil(floor(edge * EDGE_STEPS + 0.5) / EDGE_STEPS - 0.5);
}

/** Finds the pixels of one axis of a view, whose place and size were checked. */
static int cover_axis(float start, float length, CoverSpan *out) {
    double low = (double)start;
    double high = low + (double)length;
    double touched = floor(low);
    if (!(ceil(high) > touched)) {
        return MOTECH_ERR_NOT_FOUND;
    }
    CoverSpan span = {pixel_at_edge(low), pixel_at_edge(high)};
    if (!(span.to > span.from)) {
        span = (CoverSpan){touched, touched + 1.0};
    }
    bool placed = span.from >= (double)INT32_MIN && span.to <= (double)INT32_MAX;
    if (!placed || span.to - span.from > (double)INT32_MAX) {
        return MOTECH_ERR_INVALID;
    }
    *out = span;
    return MOTECH_OK;
}

int motech_viewport_cover(MoTechViewportRect view, MoTechViewportPixels *out) {
    bool placed = isfinite(view.x) && isfinite(view.y);
    bool finite = placed && isfinite(view.w) && isfinite(view.h);
    bool sized = finite && view.w > 0.0f && view.h > 0.0f;
    if (!out || !sized) {
        return MOTECH_ERR_INVALID;
    }
    CoverSpan across = {0};
    CoverSpan down = {0};
    int status = cover_axis(view.x, view.w, &across);
    if (status == MOTECH_OK) {
        status = cover_axis(view.y, view.h, &down);
    }
    if (status != MOTECH_OK) {
        return status;
    }
    *out =
        (MoTechViewportPixels){(int32_t)across.from, (int32_t)down.from,
                               (int32_t)(across.to - across.from), (int32_t)(down.to - down.from)};
    return MOTECH_OK;
}
