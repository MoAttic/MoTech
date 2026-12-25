#ifndef MOTECH_UI_REGION_H
#define MOTECH_UI_REGION_H

#include "motech/status.h"
#include "motech/ui.h"

/**
 * @module Whole screen 9 rect UI regions: four borders cut a surface into corners, edges and a
 * center, each region places its content by a policy and a grid of slots widens evenly on both
 * sides. All sizes are surface units, so no screen shape is assumed. A caller MUST check the status
 * of a call before it reads an output.
 */

/** Most slots a run may hold on one axis. */
#define MOTECH_UI_REGION_MAX_SLOTS 4096

/**
 * A region of the screen, row by row, in the order of motech_ui_nine_slice.
 * @behavior Names one of the nine parts of a screen.
 * @invariant MOTECH_UI_REGION_TOP_LEFT is 0 and MOTECH_UI_REGION_COUNT is the number of regions.
 */
typedef enum MoTechUiRegion {
    MOTECH_UI_REGION_TOP_LEFT = 0,
    MOTECH_UI_REGION_TOP,
    MOTECH_UI_REGION_TOP_RIGHT,
    MOTECH_UI_REGION_LEFT,
    MOTECH_UI_REGION_CENTER,
    MOTECH_UI_REGION_RIGHT,
    MOTECH_UI_REGION_BOTTOM_LEFT,
    MOTECH_UI_REGION_BOTTOM,
    MOTECH_UI_REGION_BOTTOM_RIGHT,
    MOTECH_UI_REGION_COUNT
} MoTechUiRegion;

/**
 * How content occupies its region.
 * @behavior FIXED keeps the content size and shrinks it evenly only when it does not fit. REPEAT
 * tiles whole copies of it. FILL scales it evenly to the largest size that fits. STRETCH gives it
 * the whole region and ignores its shape.
 * @invariant MOTECH_UI_REGION_FIXED is 0. No policy places content outside its region by more
 * than float rounding.
 */
typedef enum MoTechUiRegionPolicy {
    MOTECH_UI_REGION_FIXED = 0,
    MOTECH_UI_REGION_REPEAT,
    MOTECH_UI_REGION_FILL,
    MOTECH_UI_REGION_STRETCH
} MoTechUiRegionPolicy;

/**
 * The content of a region.
 * @behavior Holds the policy and the natural width and height of the content.
 * @invariant The content is a plain value.
 */
typedef struct MoTechUiRegionContent {
    MoTechUiRegionPolicy policy;
    float w, h;
} MoTechUiRegionContent;

/**
 * A grid of equal slots.
 * @behavior Holds the slot size, the gap between slots and the fewest columns and rows.
 * @invariant The grid is a plain value.
 */
typedef struct MoTechUiRegionGrid {
    float slot_w, slot_h, gap;
    int min_columns, min_rows;
} MoTechUiRegionGrid;

/**
 * A run of equal rectangles in columns and rows.
 * @behavior Holds the first rectangle, the distance from one slot to the next on each axis and the
 * number of columns and rows.
 * @invariant An empty region gives 0 columns and 0 rows. Otherwise both are at least 1.
 */
typedef struct MoTechUiRegionSlots {
    MoTechRect first;
    float step_x, step_y;
    int columns, rows;
} MoTechUiRegionSlots;

/**
 * Cuts a screen into its nine regions.
 * @behavior Writes the nine rectangles that the borders cut from a width by height surface, so
 * the edges and the center take all the room that a wider or taller surface adds.
 * @invariant Borders that do not fit shrink together. Every region is a cell that
 * motech_ui_region_place accepts, up to the largest float. Returns MOTECH_ERR_INVALID and leaves
 * out unchanged for a size that is not finite and positive, a border that is not finite or below 0
 * or a null out.
 */
[[nodiscard]] int motech_ui_region_layout(float width, float height, MoTechInsets borders,
                                          MoTechRect out[MOTECH_UI_REGION_COUNT]);

/**
 * Places content in a region.
 * @behavior Writes where the policy puts the content in the cell. FIXED and FILL hug the screen
 * edge of the region and center along the other axes. REPEAT centers its block of copies.
 * @invariant Leaves out unchanged on failure: MOTECH_ERR_INVALID for an unknown region or policy,
 * a cell that is not finite or has a negative size, a content size that is not finite and positive,
 * a placed size too small for a float to hold or a null out, and MOTECH_ERR_FULL for more than
 * MOTECH_UI_REGION_MAX_SLOTS copies on an axis.
 */
[[nodiscard]] int motech_ui_region_place(MoTechUiRegion region, MoTechRect cell,
                                         MoTechUiRegionContent content, MoTechUiRegionSlots *out);

/**
 * Fills a cell with a grid that widens on both sides.
 * @behavior Writes a centered run of slots that starts at the fewest columns and rows and adds
 * one on each side of an axis while both fit. A grid whose fewest slots do not fit shrinks evenly.
 * @invariant The columns minus min_columns is even, as is the rows minus min_rows. Leaves out
 * unchanged on failure: MOTECH_ERR_INVALID for a bad cell, a slot size that is not finite and
 * positive, a gap that is not finite or below 0, a fewest count outside 1 to
 * MOTECH_UI_REGION_MAX_SLOTS, a placed size too small for a float to hold or a null out, and
 * MOTECH_ERR_FULL for more than MOTECH_UI_REGION_MAX_SLOTS slots on an axis.
 */
[[nodiscard]] int motech_ui_region_grid(MoTechRect cell, MoTechUiRegionGrid grid,
                                        MoTechUiRegionSlots *out);

/**
 * Reads one rectangle of a run.
 * @behavior Writes the rectangle at the column and the row, counted from the first.
 * @invariant Leaves out unchanged on failure: MOTECH_ERR_INVALID for a null argument or a
 * rectangle that is not finite and MOTECH_ERR_NOT_FOUND for a column or a row outside the run.
 */
[[nodiscard]] int motech_ui_region_slot(const MoTechUiRegionSlots *slots, int column, int row,
                                        MoTechRect *out);

#endif
