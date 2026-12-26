#include "motech/ui_region.h"

#include <float.h>
#include <math.h>

/* Regions run row by row, this many to a row. */
constexpr int REGIONS_PER_ROW = 3;
/* A widening grid gains one slot on each side at once. */
constexpr int GRID_STRIDE = 2;
/* A repeated run gains one copy at a time. */
constexpr int REPEAT_STRIDE = 1;
/* A single placement never gains a slot. */
constexpr int SINGLE_STRIDE = 0;
constexpr double ALIGN_MIDDLE = 0.5;

/** The size of one slot and the gap to the next, in double so no sum overflows. */
typedef struct RegionTile {
    double w, h, gap;
} RegionTile;

/** How a run grows and where it sits: the fewest slots, the growth step and the alignment, 0 for
 *  the near edge and 1 for the far one. */
typedef struct RegionRun {
    int min_columns, min_rows, stride;
    double align_x, align_y;
} RegionRun;

/** True for a finite size above 0. */
static bool positive(float v) {
    return isfinite(v) && v > 0.0f;
}

/** True for a finite size of 0 or more. */
static bool not_negative(float v) {
    return isfinite(v) && v >= 0.0f;
}

/** True for a cell whose origin, size and far edges a float holds. */
static bool cell_valid(MoTechRect c) {
    bool sized = isfinite(c.x) && isfinite(c.y) && not_negative(c.w);
    bool wide = sized && not_negative(c.h) && (double)c.x + (double)c.w <= (double)FLT_MAX;
    return wide && (double)c.y + (double)c.h <= (double)FLT_MAX;
}

/** Narrows to a float, refusing a value that is out of its range. */
static bool narrow(double v, float *out) {
    if (!(fabs(v) <= (double)FLT_MAX)) {
        return false;
    }
    *out = (float)v;
    return true;
}

/** Gives v one float lower when rounding to nearest took v plus other past the float range. */
static float step_back(float v, float other) {
    return (double)v + (double)other > (double)FLT_MAX ? nextafterf(v, -FLT_MAX) : v;
}

/** Rounds one axis of a run down when its last slot would end past the float range. */
static void hold_axis(float *first, float *step, float *size, int count) {
    double end = (double)*first + (double)*step * (double)(count - 1) + (double)*size;
    if (end > (double)FLT_MAX) {
        *first = nextafterf(*first, -FLT_MAX);
        *step = nextafterf(*step, 0.0f);
        *size = nextafterf(*size, 0.0f);
    }
}

/** Counts the slots of one axis: the fewest, plus a stride for each time it still fits. */
static int axis_count(double room, double span, double advance, int base, int stride) {
    if (stride == SINGLE_STRIDE) {
        return base;
    }
    double extra = floor((room - span) / (advance * (double)stride));
    double count = (double)base + (double)stride * fmax(extra, 0.0);
    if (count > (double)MOTECH_UI_REGION_MAX_SLOTS) {
        return MOTECH_ERR_FULL;
    }
    return (int)count;
}

/** The length of a run of slots with a gap between neighbors. */
static double run_span(double size, double gap, int count) {
    return size * (double)count + gap * (double)(count - 1);
}

/** Counts both axes of a run, aligns it in the cell and writes it. */
static int region_run(MoTechRect cell, RegionTile tile, RegionRun run, MoTechUiRegionSlots *out) {
    int columns = axis_count((double)cell.w, run_span(tile.w, tile.gap, run.min_columns),
                             tile.w + tile.gap, run.min_columns, run.stride);
    int rows = axis_count((double)cell.h, run_span(tile.h, tile.gap, run.min_rows),
                          tile.h + tile.gap, run.min_rows, run.stride);
    if (columns < 0 || rows < 0) {
        return MOTECH_ERR_FULL;
    }
    double x =
        (double)cell.x + ((double)cell.w - run_span(tile.w, tile.gap, columns)) * run.align_x;
    double y = (double)cell.y + ((double)cell.h - run_span(tile.h, tile.gap, rows)) * run.align_y;
    MoTechUiRegionSlots s = {.columns = columns, .rows = rows};
    /* two slots that fit a cell are less than a float apart, so only an unused step is cut */
    double step_x = fmin(tile.w + tile.gap, (double)FLT_MAX);
    double step_y = fmin(tile.h + tile.gap, (double)FLT_MAX);
    bool placed = narrow(x, &s.first.x) && narrow(y, &s.first.y) && narrow(tile.w, &s.first.w);
    bool stepped = placed && narrow(tile.h, &s.first.h) && narrow(step_x, &s.step_x);
    bool held = stepped && narrow(step_y, &s.step_y);
    hold_axis(&s.first.x, &s.step_x, &s.first.w, columns);
    hold_axis(&s.first.y, &s.step_y, &s.first.h, rows);
    if (!held || !(s.first.w > 0.0f) || !(s.first.h > 0.0f)) {
        return MOTECH_ERR_INVALID;
    }
    *out = s;
    return MOTECH_OK;
}

/** Writes the run of an empty cell, which holds no slot. */
static int region_empty(MoTechRect cell, MoTechUiRegionSlots *out) {
    *out = (MoTechUiRegionSlots){.first = {cell.x, cell.y, 0.0f, 0.0f}};
    return MOTECH_OK;
}

/** The largest even scale at which a w by h box fits the cell. */
static double fit_scale(MoTechRect cell, double w, double h) {
    return fmin((double)cell.w / w, (double)cell.h / h);
}

int motech_ui_region_layout(float width, float height, MoTechInsets borders,
                            MoTechRect out[MOTECH_UI_REGION_COUNT]) {
    bool sized = positive(width) && positive(height);
    bool sides = not_negative(borders.left) && not_negative(borders.right);
    bool ends = not_negative(borders.top) && not_negative(borders.bottom);
    if (out == nullptr || !sized) {
        return MOTECH_ERR_INVALID;
    }
    if (!sides || !ends) {
        return MOTECH_ERR_INVALID;
    }
    motech_ui_nine_slice((MoTechRect){0.0f, 0.0f, width, height}, borders, out);
    /* a side taken as the difference of two cuts may round past a surface as wide as a float */
    for (int i = 0; i < MOTECH_UI_REGION_COUNT; i++) {
        out[i].w = step_back(out[i].w, out[i].x);
        out[i].h = step_back(out[i].h, out[i].y);
    }
    return MOTECH_OK;
}

/** Places one copy that hugs the screen edge of its region, at most as large as the cell. */
static int place_single(MoTechUiRegion region, MoTechRect cell, MoTechUiRegionContent content,
                        MoTechUiRegionSlots *out) {
    RegionTile tile = {(double)cell.w, (double)cell.h, 0.0};
    if (content.policy != MOTECH_UI_REGION_STRETCH) {
        double scale = fit_scale(cell, (double)content.w, (double)content.h);
        if (content.policy == MOTECH_UI_REGION_FIXED) {
            scale = fmin(scale, 1.0);
        }
        tile.w = fmin((double)content.w * scale, (double)cell.w);
        tile.h = fmin((double)content.h * scale, (double)cell.h);
    }
    int column = (int)region % REGIONS_PER_ROW;
    int row = (int)region / REGIONS_PER_ROW;
    RegionRun run = {1, 1, SINGLE_STRIDE, (double)column * ALIGN_MIDDLE,
                     (double)row * ALIGN_MIDDLE};
    return region_run(cell, tile, run, out);
}

/** Tiles whole copies, shrinking the content when not even one fits. */
static int place_repeat(MoTechRect cell, MoTechUiRegionContent content, MoTechUiRegionSlots *out) {
    double scale = fmin(fit_scale(cell, (double)content.w, (double)content.h), 1.0);
    RegionTile tile = {(double)content.w * scale, (double)content.h * scale, 0.0};
    RegionRun run = {1, 1, REPEAT_STRIDE, ALIGN_MIDDLE, ALIGN_MIDDLE};
    return region_run(cell, tile, run, out);
}

int motech_ui_region_place(MoTechUiRegion region, MoTechRect cell, MoTechUiRegionContent content,
                           MoTechUiRegionSlots *out) {
    bool placed = (int)region >= 0 && (int)region < MOTECH_UI_REGION_COUNT;
    bool known = (int)content.policy >= MOTECH_UI_REGION_FIXED &&
                 (int)content.policy <= MOTECH_UI_REGION_STRETCH;
    bool sized = positive(content.w) && positive(content.h);
    if (out == nullptr || !placed || !known) {
        return MOTECH_ERR_INVALID;
    }
    if (!cell_valid(cell) || !sized) {
        return MOTECH_ERR_INVALID;
    }
    if (!(cell.w > 0.0f) || !(cell.h > 0.0f)) {
        return region_empty(cell, out);
    }
    if (content.policy == MOTECH_UI_REGION_REPEAT) {
        return place_repeat(cell, content, out);
    }
    return place_single(region, cell, content, out);
}

/** True for a fewest slot count that a run can hold. */
static bool count_valid(int count) {
    return count >= 1 && count <= MOTECH_UI_REGION_MAX_SLOTS;
}

int motech_ui_region_grid(MoTechRect cell, MoTechUiRegionGrid grid, MoTechUiRegionSlots *out) {
    bool unset = out == nullptr || !cell_valid(cell);
    bool slot = positive(grid.slot_w) && positive(grid.slot_h) && not_negative(grid.gap);
    bool counted = count_valid(grid.min_columns) && count_valid(grid.min_rows);
    if (unset || !slot || !counted) {
        return MOTECH_ERR_INVALID;
    }
    if (!(cell.w > 0.0f) || !(cell.h > 0.0f)) {
        return region_empty(cell, out);
    }
    double least_w = run_span((double)grid.slot_w, (double)grid.gap, grid.min_columns);
    double least_h = run_span((double)grid.slot_h, (double)grid.gap, grid.min_rows);
    double scale = fmin(fit_scale(cell, least_w, least_h), 1.0);
    RegionTile tile = {(double)grid.slot_w * scale, (double)grid.slot_h * scale,
                       (double)grid.gap * scale};
    RegionRun run = {grid.min_columns, grid.min_rows, GRID_STRIDE, ALIGN_MIDDLE, ALIGN_MIDDLE};
    return region_run(cell, tile, run, out);
}

int motech_ui_region_slot(const MoTechUiRegionSlots *slots, int column, int row, MoTechRect *out) {
    if (slots == nullptr || out == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    bool off_column = column < 0 || column >= slots->columns;
    bool off_row = row < 0 || row >= slots->rows;
    if (off_column || off_row) {
        return MOTECH_ERR_NOT_FOUND;
    }
    MoTechRect r = slots->first;
    double x = (double)r.x + (double)column * (double)slots->step_x;
    double y = (double)r.y + (double)row * (double)slots->step_y;
    if (!narrow(x, &r.x) || !narrow(y, &r.y)) {
        return MOTECH_ERR_INVALID;
    }
    r.x = step_back(r.x, r.w);
    r.y = step_back(r.y, r.h);
    if (!cell_valid(r)) {
        return MOTECH_ERR_INVALID;
    }
    *out = r;
    return MOTECH_OK;
}
