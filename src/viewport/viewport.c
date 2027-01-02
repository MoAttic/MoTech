#include "motech/viewport.h"

#include <float.h>
#include <math.h>
#include <string.h>

constexpr float SLACK = 1e-5f;
constexpr float RATIO_PER_PERCENT = 0.01f;
/** The relative difference below which two grids are equally near the wanted cell shape. */
constexpr double GRID_TIE = 1e-4;
/** The steps of a pixel on which a GPU places a vertex, and so the finest edge a cover tells. */
constexpr double EDGE_STEPS = 256.0;
/** The floats of a projection, its columns and the place of w in a column. */
constexpr size_t MATRIX_FLOATS = 16;
constexpr size_t COLUMN_FLOATS = 4;
constexpr size_t CLIP_W = 3;

/** Tells whether v is a finite value above zero. */
static bool positive(float v) {
    return isfinite(v) && v > 0.0f;
}

/** Tells whether both sides of a surface are finite and positive. */
static bool size_ok(float width, float height) {
    return positive(width) && positive(height);
}

/** Writes a derived length or ratio, refusing one that left the float range. */
static int store(float value, float *out) {
    if (!positive(value)) {
        return MOTECH_ERR_INVALID;
    }
    *out = value;
    return MOTECH_OK;
}

int motech_viewport_aspect(float width, float height, float *out) {
    if (!out || !size_ok(width, height)) {
        return MOTECH_ERR_INVALID;
    }
    return store(width / height, out);
}

int motech_viewport_orientation(float width, float height, MoTechViewportOrientation *out) {
    if (!out || !size_ok(width, height)) {
        return MOTECH_ERR_INVALID;
    }
    if (width > height) {
        *out = MOTECH_VIEWPORT_LANDSCAPE;
    } else if (width < height) {
        *out = MOTECH_VIEWPORT_PORTRAIT;
    } else {
        *out = MOTECH_VIEWPORT_SQUARE;
    }
    return MOTECH_OK;
}

int motech_viewport_width_for(float height, float aspect, float *out) {
    if (!out || !size_ok(height, aspect)) {
        return MOTECH_ERR_INVALID;
    }
    return store(height * aspect, out);
}

int motech_viewport_height_for(float width, float aspect, float *out) {
    if (!out || !size_ok(width, aspect)) {
        return MOTECH_ERR_INVALID;
    }
    return store(width / aspect, out);
}

int motech_viewport_unit(float width, float height, float *out) {
    if (!out || !size_ok(width, height)) {
        return MOTECH_ERR_INVALID;
    }
    *out = width < height ? width : height;
    return MOTECH_OK;
}

int motech_viewport_fit(float width, float height, float aspect, MoTechViewportRect *out) {
    if (!out || !size_ok(width, height) || !positive(aspect)) {
        return MOTECH_ERR_INVALID;
    }
    float w = width;
    float h = height;
    if (width / height > aspect) {
        w = height * aspect; /* surface is wider: pillarbox */
    } else {
        /* surface is taller or equal: letterbox. The quotient can round one step past height. */
        h = fminf(width / aspect, height);
    }
    if (!size_ok(w, h)) {
        return MOTECH_ERR_INVALID;
    }
    *out = (MoTechViewportRect){(width - w) * 0.5f, (height - h) * 0.5f, w, h};
    return MOTECH_OK;
}

/** The integer square root, rounded down. The double estimate is corrected in integers. */
static uint64_t root_below(uint64_t value) {
    double estimate = sqrt((double)value);
    uint64_t root = (uint64_t)estimate;
    while (root > 0 && root > value / root) {
        root--;
    }
    while (root + 1 <= value / (root + 1)) {
        root++;
    }
    return root;
}

/** The short side that keeps the shape of long_side by short_side at the length to, at least 1. */
static uint32_t kept_side(uint32_t short_side, uint32_t long_side, uint32_t to) {
    uint64_t side = (uint64_t)short_side * to / long_side;
    return side > 0 ? (uint32_t)side : 1;
}

/** The longest long side whose shape stays inside the pixel budget. */
static uint32_t budget_side(uint32_t long_side, uint32_t short_side, uint64_t max_pixels) {
    /* the root of max_pixels * long / short, taken in double since the product may not fit */
    double estimate = sqrt((double)max_pixels * ((double)long_side / (double)short_side));
    uint64_t side = estimate < (double)long_side ? (uint64_t)estimate : long_side;
    /* a short side held at 1 spends the whole budget on the long one */
    if (kept_side(short_side, long_side, (uint32_t)side) == 1 && max_pixels < side) {
        side = max_pixels;
    }
    while (side > 1 && side > max_pixels / kept_side(short_side, long_side, (uint32_t)side)) {
        side--;
    }
    return side > 0 ? (uint32_t)side : 1;
}

/** Cuts a long side of at most `to` until its picture fits the pixel budget. */
static uint32_t fitted_side(uint32_t long_side, uint32_t short_side, uint32_t to,
                            uint64_t max_pixels) {
    if ((uint64_t)to * kept_side(short_side, long_side, to) <= max_pixels) {
        return to;
    }
    uint32_t fitted = long_side == short_side ? (uint32_t)root_below(max_pixels)
                                              : budget_side(long_side, short_side, max_pixels);
    return fitted < to ? fitted : to;
}

int motech_viewport_clamp(MoTechViewportSize size, MoTechViewportLimit limit,
                          MoTechViewportSize *out) {
    bool empty = size.width == 0 || size.height == 0;
    bool limitless = limit.max_side == 0 || limit.max_pixels == 0;
    if (!out || empty || limitless) {
        return MOTECH_ERR_INVALID;
    }
    bool wide = size.width >= size.height;
    uint32_t long_side = wide ? size.width : size.height;
    uint32_t short_side = wide ? size.height : size.width;
    uint32_t to = long_side < limit.max_side ? long_side : limit.max_side;
    to = fitted_side(long_side, short_side, to, limit.max_pixels);
    uint32_t other = kept_side(short_side, long_side, to);
    *out = (MoTechViewportSize){to, other};
    if (!wide) {
        *out = (MoTechViewportSize){other, to};
    }
    return MOTECH_OK;
}

/** Tells whether a rectangle is finite with no negative size. */
static bool rect_finite(float x, float y, float w, float h) {
    bool finite = isfinite(x) && isfinite(y) && isfinite(w);
    bool sized = w >= 0.0f && h >= 0.0f;
    return finite && isfinite(h) && sized;
}

/** True when a span ends past the surface edge, summed in double so it cannot overflow. */
static bool past_edge(float origin, float length, float size) {
    return (double)origin + (double)length > (double)size * (1.0 + (double)SLACK);
}

int motech_viewport_resolve(float width, float height, MoTechNormRect norm,
                            MoTechViewportRect *out) {
    bool unset = !out || !size_ok(width, height) || !rect_finite(norm.x, norm.y, norm.w, norm.h);
    bool before = norm.x < 0.0f || norm.y < 0.0f;
    bool beyond = norm.x + norm.w > 1.0f + SLACK || norm.y + norm.h > 1.0f + SLACK;
    if (unset || before || beyond) {
        return MOTECH_ERR_INVALID;
    }
    MoTechViewportRect r = {norm.x * width, norm.y * height, norm.w * width, norm.h * height};
    if (!rect_finite(r.x, r.y, r.w, r.h)) {
        return MOTECH_ERR_INVALID;
    }
    *out = r;
    return MOTECH_OK;
}

int motech_viewport_normalize(float width, float height, MoTechViewportRect rect,
                              MoTechNormRect *out) {
    bool unset = !out || !size_ok(width, height) || !rect_finite(rect.x, rect.y, rect.w, rect.h);
    bool before = rect.x < 0.0f || rect.y < 0.0f;
    bool beyond = past_edge(rect.x, rect.w, width) || past_edge(rect.y, rect.h, height);
    if (unset || before || beyond) {
        return MOTECH_ERR_INVALID;
    }
    *out = (MoTechNormRect){rect.x / width, rect.y / height, rect.w / width, rect.h / height};
    return MOTECH_OK;
}

int motech_viewport_safe_insets(float percent, MoTechNormInsets *out) {
    bool outside = percent < 0.0f || percent > MOTECH_VIEWPORT_MAX_SAFE_PERCENT;
    if (!out || !isfinite(percent) || outside) {
        return MOTECH_ERR_INVALID;
    }
    float f = percent * RATIO_PER_PERCENT;
    *out = (MoTechNormInsets){f, f, f, f};
    return MOTECH_OK;
}

/** Tells whether insets are finite, not negative and leave an area between them. */
static bool insets_ok(MoTechNormInsets insets) {
    bool sides = isfinite(insets.left) && isfinite(insets.right);
    bool ends = isfinite(insets.top) && isfinite(insets.bottom);
    bool negative_side = insets.left < 0.0f || insets.right < 0.0f;
    bool negative_end = insets.top < 0.0f || insets.bottom < 0.0f;
    bool negative = negative_side || negative_end;
    bool crossed = insets.left + insets.right >= 1.0f || insets.top + insets.bottom >= 1.0f;
    bool refused = negative || crossed;
    return sides && ends && !refused;
}

int motech_viewport_inset(float width, float height, MoTechNormInsets insets,
                          MoTechViewportRect *out) {
    if (!out || !size_ok(width, height) || !insets_ok(insets)) {
        return MOTECH_ERR_INVALID;
    }
    MoTechViewportRect r = {insets.left * width, insets.top * height,
                            (1.0f - insets.left - insets.right) * width,
                            (1.0f - insets.top - insets.bottom) * height};
    /* on a surface of the smallest floats the area left can round away */
    if (!size_ok(r.w, r.h)) {
        return MOTECH_ERR_INVALID;
    }
    *out = r;
    return MOTECH_OK;
}

int motech_viewport_flip_y(int32_t target_h, int32_t px_y, int32_t px_h, int32_t *out) {
    bool sizeless = target_h < 1 || px_h < 1;
    bool outside = px_y >= target_h || (int64_t)px_y + px_h <= 0;
    if (!out || sizeless || outside) {
        return MOTECH_ERR_INVALID;
    }
    /* a span that shares a row with the target lands between -px_h and target_h */
    *out = (int32_t)((int64_t)target_h - px_y - px_h);
    return MOTECH_OK;
}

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
    if (!out || !placed || !size_ok(view.w, view.h)) {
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

/** Tells whether a grid can cut an area: it has pixels, starts on the target and ends in range. */
static bool area_ok(MoTechViewportPixels area) {
    bool placed = area.px_x >= 0 && area.px_y >= 0;
    bool sized = area.px_w > 0 && area.px_h > 0;
    if (!placed || !sized) {
        return false;
    }
    return area.px_x <= INT32_MAX - area.px_w && area.px_y <= INT32_MAX - area.px_h;
}

/** Tells whether a value names a way for the last row to stand. */
static bool last_row_ok(MoTechViewportLastRow last_row) {
    return (uint32_t)last_row <= (uint32_t)MOTECH_VIEWPORT_ROW_SPREAD;
}

/** The rows that hold count cells, the last one filled in part. */
static uint32_t rows_for(uint32_t count, uint32_t columns) {
    return count / columns + (count % columns != 0 ? 1 : 0);
}

/** The aspect of a cell over the aspect it aims for. It only falls as the columns grow. */
static double cell_shape(const MoTechViewportGridSpec *spec, uint32_t columns) {
    uint32_t rows = rows_for(spec->count, columns);
    double width = (double)spec->area.px_w / (double)columns;
    double height = (double)spec->area.px_h / (double)rows;
    return width / height / (double)spec->cell_aspect;
}

/** The columns from low to high whose cells come nearest to the wanted shape. */
static uint32_t nearest_columns(const MoTechViewportGridSpec *spec, uint32_t low, uint32_t high) {
    uint32_t first = low;
    uint32_t last = high;
    /* the first grid whose cells are no wider than wanted, so the best is it or the one before */
    while (first < last) {
        uint32_t middle = first + (last - first) / 2;
        if (cell_shape(spec, middle) <= 1.0) {
            last = middle;
        } else {
            first = middle + 1;
        }
    }
    if (first == low) {
        return low;
    }
    /* above 1 the wider cell is further off as a ratio, below 1 the narrower one is */
    double balance = cell_shape(spec, first - 1) * cell_shape(spec, first);
    bool more = fabs(balance - 1.0) <= GRID_TIE ? spec->prefer_columns : balance > 1.0;
    return more ? first : first - 1;
}

/** Tells whether a grid has cells, no more columns than cells and a shape for each of them. */
static bool spec_ok(const MoTechViewportGridSpec *spec) {
    bool counted = spec->count != 0 && spec->columns <= spec->count;
    bool shaped = area_ok(spec->area) && positive(spec->cell_aspect) && last_row_ok(spec->last_row);
    return counted && shaped;
}

int motech_viewport_grid_plan(const MoTechViewportGridSpec *spec, MoTechViewportGridLayout *out) {
    if (!spec || !out || !spec_ok(spec)) {
        return MOTECH_ERR_INVALID;
    }
    /* fewer columns leave a row without a pixel, and more leave a column without one */
    uint32_t low = rows_for(spec->count, (uint32_t)spec->area.px_h);
    uint32_t high = (uint32_t)spec->area.px_w;
    high = high < spec->count ? high : spec->count;
    bool outside = spec->columns < low || spec->columns > high;
    if (spec->columns != 0 && outside) {
        return MOTECH_ERR_FULL;
    }
    if (low > high) {
        return MOTECH_ERR_FULL;
    }
    uint32_t columns = spec->columns != 0 ? spec->columns : nearest_columns(spec, low, high);
    uint32_t rows = rows_for(spec->count, columns);
    *out = (MoTechViewportGridLayout){.area = spec->area,
                                      .count = spec->count,
                                      .columns = columns,
                                      .rows = rows,
                                      .last_columns = spec->count - (rows - 1) * columns,
                                      .last_row = spec->last_row};
    return MOTECH_OK;
}

/** Tells whether a layout is one that a plan can make. */
static bool layout_ok(const MoTechViewportGridLayout *layout) {
    bool planned = layout && area_ok(layout->area) && last_row_ok(layout->last_row);
    bool columned = planned && layout->count > 0 && layout->columns > 0;
    bool fitted = columned && layout->columns <= layout->count &&
                  layout->columns <= (uint32_t)layout->area.px_w;
    bool rowed = fitted && layout->rows <= (uint32_t)layout->area.px_h &&
                 layout->rows == rows_for(layout->count, layout->columns);
    return rowed && layout->last_columns == layout->count - (layout->rows - 1) * layout->columns;
}

/** The pixel where a step of a length cut into steps starts. Both neighbors read the same one. */
static int32_t edge_at(int32_t length, uint64_t step, uint64_t steps) {
    /* a step is at most twice the length, so the product stays below 2 to the power of 63 */
    return (int32_t)((uint64_t)length * step / steps);
}

/** Reads one view of a layout that was checked, at an index below its count. */
static MoTechViewportCell cell_of(const MoTechViewportGridLayout *layout, uint32_t index) {
    uint32_t column = index % layout->columns;
    uint32_t row = index / layout->columns;
    /* in half columns, so a short row can stand in the middle */
    uint64_t step = (uint64_t)column * 2;
    uint64_t steps = (uint64_t)layout->columns * 2;
    if (row == layout->rows - 1) {
        uint64_t spare = layout->columns - layout->last_columns;
        if (layout->last_row == MOTECH_VIEWPORT_ROW_CENTER) {
            step += spare;
        } else if (layout->last_row == MOTECH_VIEWPORT_ROW_RIGHT) {
            step += spare * 2;
        } else if (layout->last_row == MOTECH_VIEWPORT_ROW_SPREAD) {
            steps = (uint64_t)layout->last_columns * 2;
        }
    }
    int32_t left = edge_at(layout->area.px_w, step, steps);
    int32_t right = edge_at(layout->area.px_w, step + 2, steps);
    int32_t top = edge_at(layout->area.px_h, row, layout->rows);
    int32_t bottom = edge_at(layout->area.px_h, (uint64_t)row + 1, layout->rows);
    return (MoTechViewportCell){.scissor = {.px_x = layout->area.px_x + left,
                                            .px_y = layout->area.px_y + top,
                                            .px_w = right - left,
                                            .px_h = bottom - top},
                                .aspect = (float)((double)(right - left) / (double)(bottom - top)),
                                .column = column,
                                .row = row};
}

int motech_viewport_grid_cell(const MoTechViewportGridLayout *layout, uint32_t index,
                              MoTechViewportCell *out) {
    if (!out || !layout_ok(layout) || index >= layout->count) {
        return MOTECH_ERR_INVALID;
    }
    *out = cell_of(layout, index);
    return MOTECH_OK;
}

int motech_viewport_grid_fill(const MoTechViewportGridLayout *layout, MoTechViewportCell *cells,
                              size_t capacity) {
    if (!cells || !layout_ok(layout)) {
        return MOTECH_ERR_INVALID;
    }
    if (capacity < layout->count) {
        return MOTECH_ERR_FULL;
    }
    for (uint32_t i = 0; i < layout->count; i++) {
        cells[i] = cell_of(layout, i);
    }
    return MOTECH_OK;
}

/** The pixels from one edge up to the next. */
typedef struct PixelSpan {
    int64_t from, to;
} PixelSpan;

/** Rounds both edges of a span to pixels. False when an edge or the length leaves int32_t. */
static bool pixel_span(float origin, float length, PixelSpan *out) {
    double from = floor((double)origin + 0.5);
    double to = floor((double)origin + (double)length + 0.5);
    if (from < (double)INT32_MIN || to > (double)INT32_MAX || to - from > (double)INT32_MAX) {
        return false;
    }
    *out = (PixelSpan){(int64_t)from, (int64_t)to};
    return true;
}

/** The part of a span on a target that starts at 0. It is empty or reversed off the target. */
static PixelSpan cut_span(PixelSpan span, uint32_t size) {
    PixelSpan cut = span;
    if (cut.from < 0) {
        cut.from = 0;
    }
    if (!(cut.to < size)) {
        cut.to = size;
    }
    return cut;
}

/** Joins two spans that hold pixels into a rectangle. */
static MoTechViewportPixels join_spans(PixelSpan x, PixelSpan y) {
    return (MoTechViewportPixels){(int32_t)x.from, (int32_t)y.from, (int32_t)(x.to - x.from),
                                  (int32_t)(y.to - y.from)};
}

/** Tells whether both sides of a target are at least 1 and in the range of a pixel rectangle. */
static bool target_ok(MoTechViewportSize target) {
    bool wide = target.width > 0 && target.width <= INT32_MAX;
    bool tall = target.height > 0 && target.height <= INT32_MAX;
    return wide && tall;
}

int motech_viewport_subview_resolve(MoTechViewportSize target, MoTechViewportRect bay,
                                    MoTechSubViewport *out) {
    PixelSpan x = {0, 0};
    PixelSpan y = {0, 0};
    bool unusable = !out || !target_ok(target) || !rect_finite(bay.x, bay.y, bay.w, bay.h);
    if (unusable || !pixel_span(bay.x, bay.w, &x) || !pixel_span(bay.y, bay.h, &y)) {
        return MOTECH_ERR_INVALID;
    }
    PixelSpan shown_x = cut_span(x, target.width);
    PixelSpan shown_y = cut_span(y, target.height);
    if (shown_x.from >= shown_x.to || shown_y.from >= shown_y.to) {
        return MOTECH_ERR_NOT_FOUND;
    }
    *out =
        (MoTechSubViewport){.viewport = join_spans(x, y),
                            .scissor = join_spans(shown_x, shown_y),
                            .aspect = (float)((double)(x.to - x.from) / (double)(y.to - y.from))};
    return MOTECH_OK;
}

/** Tells whether a float holds a value that was worked out in double. False for a NaN. */
static bool float_holds(double value) {
    return fabs(value) <= (double)FLT_MAX;
}

/** Tells whether a bay is finite and has an area. */
static bool bay_ok(MoTechViewportRect bay) {
    return rect_finite(bay.x, bay.y, bay.w, bay.h) && bay.w > 0.0f && bay.h > 0.0f;
}

/** Tells whether a camera has a picture shape and a panel with an area inside its picture. */
static bool camera_ok(const MoTechSubViewportCamera *camera) {
    MoTechNormRect panel = camera->panel;
    bool finite = positive(camera->aspect) && rect_finite(panel.x, panel.y, panel.w, panel.h);
    bool sized = panel.w > 0.0f && panel.h > 0.0f;
    bool placed = panel.x >= 0.0f && panel.y >= 0.0f;
    bool within_edges = !past_edge(panel.x, panel.w, 1.0f) && !past_edge(panel.y, panel.h, 1.0f);
    bool bounded = sized && placed && within_edges;
    return finite && bounded;
}

/** Tells whether a fit draws something: two scales above zero and two finite offsets. */
static bool fit_ok(const MoTechSubViewportFit *fit) {
    return size_ok(fit->scale_x, fit->scale_y) && isfinite(fit->offset_x) &&
           isfinite(fit->offset_y);
}

/** Writes a fit, refusing one that left the float range. */
static int store_fit(double scale_x, double scale_y, double offset_x, double offset_y,
                     MoTechSubViewportFit *out) {
    bool scales = float_holds(scale_x) && float_holds(scale_y);
    bool offsets = float_holds(offset_x) && float_holds(offset_y);
    if (!scales || !offsets) {
        return MOTECH_ERR_INVALID;
    }
    MoTechSubViewportFit fit = {(float)scale_x, (float)scale_y, (float)offset_x, (float)offset_y};
    if (!fit_ok(&fit)) {
        return MOTECH_ERR_INVALID;
    }
    *out = fit;
    return MOTECH_OK;
}

int motech_viewport_embed_fit(MoTechViewportSize target, MoTechViewportRect bay,
                              const MoTechSubViewportCamera *camera, MoTechSubViewportFit *out) {
    bool unset = !camera || !out || !target_ok(target);
    if (unset || !bay_ok(bay) || !camera_ok(camera)) {
        return MOTECH_ERR_INVALID;
    }
    MoTechNormRect panel = camera->panel;
    double aspect = (double)camera->aspect;
    /* the whole picture in pixels: the panel fills the bay along the side that runs out first */
    double by_height = (double)bay.h / (double)panel.h;
    double by_width = (double)bay.w / (double)panel.w / aspect;
    double picture_h = by_height < by_width ? by_height : by_width;
    double picture_w = picture_h * aspect;
    double panel_x = (double)panel.x + (double)panel.w * 0.5;
    double panel_y = (double)panel.y + (double)panel.h * 0.5;
    double center_x = (double)bay.x + (double)bay.w * 0.5 + (0.5 - panel_x) * picture_w;
    double center_y = (double)bay.y + (double)bay.h * 0.5 + (0.5 - panel_y) * picture_h;
    return store_fit(picture_w / target.width, picture_h / target.height,
                     2.0 * center_x / target.width - 1.0, 1.0 - 2.0 * center_y / target.height,
                     out);
}

int motech_viewport_embed_pull_back(MoTechViewportSize target, MoTechViewportRect bay, float scale,
                                    float anchor, MoTechSubViewportFit *fit) {
    bool scaled = scale > 0.0f && scale <= 1.0f;
    bool anchored = anchor >= 0.0f && anchor <= MOTECH_VIEWPORT_MAX_ANCHOR;
    if (!fit || !target_ok(target) || !bay_ok(bay)) {
        return MOTECH_ERR_INVALID;
    }
    if (!scaled || !anchored || !fit_ok(fit)) {
        return MOTECH_ERR_INVALID;
    }
    double kept = (double)scale;
    double still_x = (2.0 * (double)bay.x + (double)bay.w) / target.width - 1.0;
    double still_y = 1.0 - 2.0 * ((double)bay.y + (double)anchor * (double)bay.h) / target.height;
    return store_fit((double)fit->scale_x * kept, (double)fit->scale_y * kept,
                     still_x * (1.0 - kept) + (double)fit->offset_x * kept,
                     still_y * (1.0 - kept) + (double)fit->offset_y * kept, fit);
}

int motech_viewport_embed_project(const MoTechSubViewportFit *fit,
                                  const float projection[MATRIX_FLOATS], float out[MATRIX_FLOATS]) {
    bool unset = !fit || !projection || !out;
    if (unset || !fit_ok(fit)) {
        return MOTECH_ERR_INVALID;
    }
    float folded[MATRIX_FLOATS];
    for (size_t column = 0; column < MATRIX_FLOATS; column += COLUMN_FLOATS) {
        const float *in = &projection[column];
        double w = (double)in[CLIP_W];
        double x = (double)fit->scale_x * (double)in[0] + (double)fit->offset_x * w;
        double y = (double)fit->scale_y * (double)in[1] + (double)fit->offset_y * w;
        bool held = float_holds(x) && float_holds(y);
        bool finite = isfinite(in[2]) && isfinite(in[CLIP_W]);
        if (!held || !finite) {
            return MOTECH_ERR_INVALID;
        }
        folded[column] = (float)x;
        folded[column + 1] = (float)y;
        folded[column + 2] = in[2];
        folded[column + CLIP_W] = in[CLIP_W];
    }
    memcpy(out, folded, sizeof folded);
    return MOTECH_OK;
}

int motech_viewport_bay_step(MoTechViewportBay *bay, const MoTechBayContent *wanted, bool ready,
                             uint64_t *released) {
    if (!bay || !wanted || !released) {
        return MOTECH_ERR_INVALID;
    }
    uint64_t before = bay->shown.id;
    if (wanted->id == 0) {
        *bay = (MoTechViewportBay){.phase = MOTECH_BAY_VACANT};
        *released = before;
        return MOTECH_OK;
    }
    if (ready) {
        *released = before != wanted->id ? before : 0;
        *bay = (MoTechViewportBay){.phase = MOTECH_BAY_LIVE, .shown = *wanted};
        return MOTECH_OK;
    }
    if (before == wanted->id) {
        return MOTECH_ERR_CONTRACT;
    }
    bay->phase = before != 0 ? MOTECH_BAY_HELD : MOTECH_BAY_PENDING;
    *released = 0;
    return MOTECH_OK;
}

int motech_viewport_bays_ready(const MoTechViewportBay *bays, size_t count, bool *out) {
    if (!bays || !out) {
        return MOTECH_ERR_INVALID;
    }
    bool ready = true;
    for (size_t i = 0; i < count; i++) {
        ready = ready && bays[i].phase != MOTECH_BAY_UNSET && bays[i].phase != MOTECH_BAY_PENDING;
    }
    *out = ready;
    return MOTECH_OK;
}
