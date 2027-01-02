#ifndef MOTECH_VIEWPORT_H
#define MOTECH_VIEWPORT_H

#include <stddef.h>
#include <stdint.h>

#include "motech/status.h"

/**
 * @module Generic normalized layout, aspect derivation, safe insets, split screen grids and 3D bays
 * inside a UI, for any surface size. A surface size MUST be finite and positive. Whole pixels count
 * from the top left corner of the target. Nothing here allocates or draws.
 */

/**
 * A rectangle in surface units.
 * @behavior Holds the origin x, y and the size w, h as floats.
 * @invariant A value is a plain copy with no hidden state.
 */
typedef struct MoTechViewportRect {
    float x, y, w, h;
} MoTechViewportRect;

/**
 * A rectangle in normalized units, where 0 to 1 spans the whole surface on each axis.
 * @behavior Holds the origin x, y and the size w, h as fractions of the surface.
 * @invariant A value is a plain copy with no hidden state.
 */
typedef struct MoTechNormRect {
    float x, y, w, h;
} MoTechNormRect;

/**
 * Border widths as fractions of the surface: left and right of the width, top and bottom of the
 * height.
 * @behavior Holds the four normalized insets.
 * @invariant A value is a plain copy with no hidden state.
 */
typedef struct MoTechNormInsets {
    float left, top, right, bottom;
} MoTechNormInsets;

/**
 * The orientation of a surface.
 * @behavior Names whether a surface is wider than tall, taller than wide or square.
 * @invariant MOTECH_VIEWPORT_LANDSCAPE is 0.
 */
typedef enum MoTechViewportOrientation {
    MOTECH_VIEWPORT_LANDSCAPE = 0,
    MOTECH_VIEWPORT_PORTRAIT,
    MOTECH_VIEWPORT_SQUARE
} MoTechViewportOrientation;

#define MOTECH_VIEWPORT_MAX_SAFE_PERCENT 15.0f

/**
 * Aspect of a surface.
 * @behavior Writes width divided by height.
 * @invariant Returns MOTECH_ERR_INVALID and leaves out unchanged for a size that is not finite
 * and positive, a quotient that a float holds only as zero or infinity, or a null out.
 */
int motech_viewport_aspect(float width, float height, float *out);
/**
 * Orientation of a surface.
 * @behavior Writes whether the size is wide, tall or square.
 * @invariant Returns MOTECH_ERR_INVALID and leaves out unchanged for a size that is not finite
 * and positive, or a null out.
 */
int motech_viewport_orientation(float width, float height, MoTechViewportOrientation *out);
/**
 * Derives a width from a height and an aspect.
 * @behavior Writes height times aspect.
 * @invariant Returns MOTECH_ERR_INVALID and leaves out unchanged when an input or the result is not
 * finite and positive, or out is null.
 */
int motech_viewport_width_for(float height, float aspect, float *out);
/**
 * Derives a height from a width and an aspect.
 * @behavior Writes width divided by aspect.
 * @invariant Returns MOTECH_ERR_INVALID and leaves out unchanged when an input or the result is not
 * finite and positive, or out is null.
 */
int motech_viewport_height_for(float width, float aspect, float *out);
/**
 * The unit of a surface, the length of its shorter side, so one layout reads the same in
 * landscape and portrait.
 * @behavior Writes the smaller of width and height.
 * @invariant Returns MOTECH_ERR_INVALID and leaves out unchanged for a size that is not finite
 * and positive, or a null out.
 */
int motech_viewport_unit(float width, float height, float *out);
/**
 * Fits the largest rectangle of a given aspect inside a surface, centered, so the rest is a
 * letterbox or pillarbox.
 * @behavior Writes the fitted rectangle in surface units.
 * @invariant The rectangle lies inside the surface and keeps the requested aspect. Returns
 * MOTECH_ERR_INVALID and leaves out unchanged for an input that is not finite and positive, a
 * fitted side too small for a float to hold or a null out.
 */
int motech_viewport_fit(float width, float height, float aspect, MoTechViewportRect *out);

/**
 * A surface size in whole pixels.
 * @behavior Holds the width and the height.
 * @invariant A value is a plain copy with no hidden state.
 */
typedef struct MoTechViewportSize {
    uint32_t width, height;
} MoTechViewportSize;

/**
 * What a device takes of one surface.
 * @behavior Holds the longest side and the most pixels.
 * @invariant A value is a plain copy with no hidden state.
 */
typedef struct MoTechViewportLimit {
    uint32_t max_side;
    uint64_t max_pixels;
} MoTechViewportLimit;

/**
 * Scales a surface size down to what a device takes, keeping its shape. A game sizes its targets
 * and its drawable with the side limit of the GPU, and a software surface with a pixel budget too.
 * @behavior Writes the size unchanged when it fits. Otherwise it writes the same shape at the
 * largest scale, rounded down, whose sides are at most max_side and whose pixels are at most
 * max_pixels.
 * @invariant No product overflows for any input. Neither side of the result is below 1 or above
 * the side asked for. Returns MOTECH_ERR_INVALID and leaves out unchanged for a size or a limit of
 * 0 or a null out.
 */
int motech_viewport_clamp(MoTechViewportSize size, MoTechViewportLimit limit,
                          MoTechViewportSize *out);
/**
 * Turns a normalized rectangle into surface units.
 * @behavior Scales x and w by the width and y and h by the height.
 * @invariant Returns MOTECH_ERR_INVALID and leaves out unchanged for a bad size, a non finite or
 * negative sized rectangle, an origin below 0, a far edge that passes 1 by more than float
 * rounding, a result beyond the float range or a null out.
 */
int motech_viewport_resolve(float width, float height, MoTechNormRect norm,
                            MoTechViewportRect *out);
/**
 * Turns a rectangle in surface units into a normalized one.
 * @behavior Divides x and w by the width and y and h by the height.
 * @invariant Returns MOTECH_ERR_INVALID and leaves out unchanged for a bad size, a non finite or
 * negative sized rectangle, an origin below 0, a far edge that passes the surface by more than
 * float rounding or a null out.
 */
int motech_viewport_normalize(float width, float height, MoTechViewportRect rect,
                              MoTechNormRect *out);
/**
 * Safe inset of a surface: percent of each dimension cut from every side.
 * @behavior Writes the same normalized fraction on all four sides.
 * @invariant Returns MOTECH_ERR_INVALID and leaves out unchanged for a percent that is not
 * finite, below 0 or above MOTECH_VIEWPORT_MAX_SAFE_PERCENT, or a null out. The percent is never
 * clamped.
 */
int motech_viewport_safe_insets(float percent, MoTechNormInsets *out);
/**
 * Applies normalized insets to a surface.
 * @behavior Writes the rectangle left inside the insets, in surface units.
 * @invariant Returns MOTECH_ERR_INVALID and leaves out unchanged for a bad size, an inset that is
 * not finite or below 0, insets that leave no area on either axis or a null out.
 */
int motech_viewport_inset(float width, float height, MoTechNormInsets insets,
                          MoTechViewportRect *out);

/**
 * A rectangle in whole pixels, from the top left corner of its target with y down.
 * @behavior Holds the corner px_x, px_y and the size px_w, px_h.
 * @invariant A value is a plain copy with no hidden state.
 */
typedef struct MoTechViewportPixels {
    int32_t px_x, px_y, px_w, px_h;
} MoTechViewportPixels;

/**
 * Turns a top left row into the bottom left row that OpenGL and GLES take for a viewport or a
 * scissor. The column stays as it is.
 * @behavior Writes target_h minus px_y minus px_h.
 * @invariant The same call turns the result back. A span that hangs over an edge of the target is
 * turned too. Returns MOTECH_ERR_INVALID and leaves out unchanged for a height below 1, a span that
 * shares no row with the target or a null out. No input overflows.
 */
[[nodiscard]] int motech_viewport_flip_y(int32_t target_h, int32_t px_y, int32_t px_h,
                                         int32_t *out);

/**
 * How the last row of a grid stands when it has fewer cells than columns.
 * @behavior Names a row at the left, the middle or the right, or one whose cells share its width.
 * @invariant MOTECH_VIEWPORT_ROW_LEFT is 0. A full last row is the same for every value.
 */
typedef enum MoTechViewportLastRow {
    MOTECH_VIEWPORT_ROW_LEFT = 0,
    MOTECH_VIEWPORT_ROW_CENTER,
    MOTECH_VIEWPORT_ROW_RIGHT,
    MOTECH_VIEWPORT_ROW_SPREAD
} MoTechViewportLastRow;

/**
 * The whole pixels of a view that is placed in fractions of a pixel, such as a split screen laid
 * out in units of its own and scaled to a target. The scissor, the 3D camera and the HUD of a view
 * take them all from here.
 * @behavior Writes the pixels whose center lies in the view, which are those a fill of it draws.
 * An edge is read to 1/256 of a pixel, so float rounding never moves one that two views share.
 * @invariant Views that share an edge share no pixel and leave none between them, for any number of
 * views and any scale. A view that holds no pixel center takes the one pixel it starts in, which a
 * neighbor MAY hold too. The pixels are not cut to a target. Leaves out unchanged on a refusal:
 * MOTECH_ERR_NOT_FOUND for a view too small to touch a pixel, and MOTECH_ERR_INVALID for a place
 * that is not finite, a size that is not finite and positive, pixels beyond int32_t or a null out.
 */
[[nodiscard]] int motech_viewport_cover(MoTechViewportRect view, MoTechViewportPixels *out);

/**
 * What a split screen asks for. The count has no limit but the pixels of the area.
 * @behavior Holds the area to cut, the views, the shape a cell aims for, a fixed number of columns
 * or 0 to choose it by that shape, the last row and whether a tie goes to more columns.
 * @invariant A value is a plain copy with no hidden state.
 */
typedef struct MoTechViewportGridSpec {
    MoTechViewportPixels area; /* the whole target, or what its safe margins leave */
    uint32_t count;
    float cell_aspect;
    uint32_t columns;
    MoTechViewportLastRow last_row;
    bool prefer_columns;
} MoTechViewportGridSpec;

/**
 * A planned split screen. It stays valid until the area or the count changes.
 * @behavior Holds the area, the views, the grid and the cells of its last row.
 * @invariant Only motech_viewport_grid_plan makes one, and it holds no pointer.
 */
typedef struct MoTechViewportGridLayout {
    MoTechViewportPixels area;
    uint32_t count, columns, rows, last_columns;
    MoTechViewportLastRow last_row;
} MoTechViewportGridLayout;

/**
 * One view of a split screen. The 3D camera and the HUD of a player share it.
 * @behavior Holds the scissor, which is the viewport too, the aspect of those exact pixels and the
 * place in the grid.
 * @invariant The aspect is px_w divided by px_h.
 */
typedef struct MoTechViewportCell {
    MoTechViewportPixels scissor;
    float aspect;
    uint32_t column, row;
} MoTechViewportCell;

/**
 * Plans a split screen for any number of views.
 * @behavior Writes the grid whose cells come nearest to cell_aspect, or the one with the columns
 * asked for.
 * @invariant Every cell holds at least one pixel. The cost grows with the logarithm of the count.
 * Leaves out unchanged on a refusal: MOTECH_ERR_FULL when the area has too few pixels for the
 * views or the columns, and MOTECH_ERR_INVALID for a count of 0, more columns than views, an area
 * that is empty, starts below 0 or ends past INT32_MAX, an aspect that is not finite and positive,
 * an unknown last row or a null pointer.
 */
[[nodiscard]] int motech_viewport_grid_plan(const MoTechViewportGridSpec *spec,
                                            MoTechViewportGridLayout *out);
/**
 * Reads one view of a planned split screen, counted from 0 along the rows.
 * @behavior Writes the pixels, the aspect and the place of the view.
 * @invariant Neighbors share one edge, so no pixel lies between two cells or in both, and the sizes
 * of the cells of one row or one column differ by at most one pixel. Returns MOTECH_ERR_INVALID and
 * leaves out unchanged for an index past the count, a layout no plan made or a null pointer.
 */
[[nodiscard]] int motech_viewport_grid_cell(const MoTechViewportGridLayout *layout, uint32_t index,
                                            MoTechViewportCell *out);
/**
 * Reads every view of a planned split screen into memory of the caller.
 * @behavior Writes count cells in the order of their index.
 * @invariant Leaves cells unchanged on a refusal: MOTECH_ERR_FULL for a capacity below the count
 * and MOTECH_ERR_INVALID for a layout no plan made or a null pointer.
 */
[[nodiscard]] int motech_viewport_grid_fill(const MoTechViewportGridLayout *layout,
                                            MoTechViewportCell *cells, size_t capacity);

/**
 * One 3D bay of a UI on its target.
 * @behavior Holds the viewport, which may hang over the target while its panel slides, the scissor,
 * which is the part on the target, and the aspect of the viewport.
 * @invariant The aspect is px_w divided by px_h of the viewport. The scissor is never empty.
 */
typedef struct MoTechSubViewport {
    MoTechViewportPixels viewport, scissor;
    float aspect;
} MoTechSubViewport;

/**
 * Puts a bay in surface units on the pixels of its target, for a camera of its own.
 * @behavior Rounds each edge of the bay to the nearest pixel and cuts the scissor to the target.
 * @invariant Bays that share an edge share no pixel. Leaves out unchanged on a refusal:
 * MOTECH_ERR_NOT_FOUND when the bay covers no pixel of the target, so there is nothing to draw, and
 * MOTECH_ERR_INVALID for a target side of 0 or past INT32_MAX, a bay that is not finite, has a
 * negative size or leaves the range of int32_t, or a null out.
 */
[[nodiscard]] int motech_viewport_subview_resolve(MoTechViewportSize target, MoTechViewportRect bay,
                                                  MoTechSubViewport *out);

/**
 * A camera whose picture holds the content of a bay in one panel.
 * @behavior Holds the panel as fractions of the picture, from its top left, and the picture aspect.
 * @invariant A value is a plain copy with no hidden state.
 */
typedef struct MoTechSubViewportCamera {
    MoTechNormRect panel;
    float aspect;
} MoTechSubViewportCamera;

/**
 * The scale and the offset that a fit puts on clip x and y.
 * @behavior Holds the four factors, with clip y up.
 * @invariant A value is a plain copy with no hidden state.
 */
typedef struct MoTechSubViewportFit {
    float scale_x, scale_y;
    float offset_x, offset_y;
} MoTechSubViewportFit;

/**
 * Fits the panel of a camera into a bay. The draw then uses the whole target as its viewport and
 * the scissor of motech_viewport_subview_resolve.
 * @behavior Writes the fit that puts the center of the panel on the center of the bay, as large as
 * the bay allows, with one scale for both axes in pixels.
 * @invariant Returns MOTECH_ERR_INVALID and leaves out unchanged for a target side of 0 or past
 * INT32_MAX, a bay or a panel that is not finite or has no area, a panel that leaves its picture,
 * an aspect that is not finite and positive, a result beyond the float range or a null pointer.
 */
[[nodiscard]] int motech_viewport_embed_fit(MoTechViewportSize target, MoTechViewportRect bay,
                                            const MoTechSubViewportCamera *camera,
                                            MoTechSubViewportFit *out);

#define MOTECH_VIEWPORT_MAX_ANCHOR 1.5f
/**
 * Pulls a fitted camera back from content that is larger than its bay.
 * @behavior Shrinks the picture by scale around the point that lies anchor bay heights below the
 * top of the bay, in the middle of its width.
 * @invariant A scale of 1 changes nothing. Returns MOTECH_ERR_INVALID and leaves fit unchanged for
 * a bad target or bay, a scale of 0 or outside 0 to 1, an anchor outside 0 to
 * MOTECH_VIEWPORT_MAX_ANCHOR, a bad fit, a result beyond the float range or a null fit.
 */
[[nodiscard]] int motech_viewport_embed_pull_back(MoTechViewportSize target, MoTechViewportRect bay,
                                                  float scale, float anchor,
                                                  MoTechSubViewportFit *fit);
/**
 * Folds a fit into a projection of 16 floats in column major order.
 * @behavior Writes the projection with clip x and y scaled and moved. Depth and w stay as they are.
 * @invariant out MAY be projection itself. Returns MOTECH_ERR_INVALID and leaves out unchanged for
 * a bad fit, a projection or a result that is not finite or a null pointer.
 */
[[nodiscard]] int motech_viewport_embed_project(const MoTechSubViewportFit *fit,
                                                const float projection[16], float out[16]);

/**
 * Where a bay stands between a request for content and the picture of it.
 * @behavior Names a bay that was never stepped, one that wants nothing, one that wants content and
 * has none to show, one that holds the content before it and one that shows what it wants.
 * @invariant MOTECH_BAY_UNSET is 0, so zeroed memory is a new bay.
 */
typedef enum MoTechBayPhase {
    MOTECH_BAY_UNSET = 0,
    MOTECH_BAY_VACANT,
    MOTECH_BAY_PENDING,
    MOTECH_BAY_HELD,
    MOTECH_BAY_LIVE
} MoTechBayPhase;

/**
 * The content of a bay with the framing it is drawn with.
 * @behavior Holds an id, the camera and the pull back. An id of 0 wants nothing, as an empty seat.
 * @invariant A reload of the same model or level is new content and takes a new id.
 */
typedef struct MoTechBayContent {
    uint64_t id;
    MoTechSubViewportCamera camera;
    float pull_scale, pull_anchor;
} MoTechBayContent;

/**
 * The state of one bay, kept by the caller from frame to frame.
 * @behavior Holds the phase and the content that the bay shows.
 * @invariant shown has an id of 0 unless the phase is MOTECH_BAY_HELD or MOTECH_BAY_LIVE.
 */
typedef struct MoTechViewportBay {
    MoTechBayPhase phase;
    MoTechBayContent shown;
} MoTechViewportBay;

/**
 * Steps a bay once per frame, before it is drawn. The caller draws bay->shown with its own framing.
 * @behavior Shows the wanted content in the frame it is ready. Until then it keeps the content
 * before it. Writes the id that left the bay to released, or 0.
 * @invariant ready is true only when a draw in this frame gives the whole picture, with every load
 * and upload done. The caller keeps shown content drawable until released names it, so a bay that
 * has shown content never goes blank before it wants nothing. Leaves both outputs unchanged on a
 * refusal: MOTECH_ERR_CONTRACT when content that is shown is no longer ready, since it was dropped
 * too early, and MOTECH_ERR_INVALID for a null pointer.
 */
[[nodiscard]] int motech_viewport_bay_step(MoTechViewportBay *bay, const MoTechBayContent *wanted,
                                           bool ready, uint64_t *released);
/**
 * Tells whether a page may uncover its bays, such as by opening its doors.
 * @behavior Writes true when no bay is MOTECH_BAY_UNSET or MOTECH_BAY_PENDING.
 * @invariant Returns MOTECH_ERR_INVALID and leaves out unchanged for a null pointer.
 */
[[nodiscard]] int motech_viewport_bays_ready(const MoTechViewportBay *bays, size_t count,
                                             bool *out);

#endif
