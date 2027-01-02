<!-- motech:generated, do not edit by hand -->
[Prev](../ui/wordmark.md) | [Up](../../Home.md) | Next

# viewport

Generic normalized layout, aspect derivation, safe insets, split screen grids and 3D bays inside a UI, for any surface size. A surface size MUST be finite and positive. Whole pixels count from the top left corner of the target. Nothing here allocates or draws.

- Module: `viewport`
- Header: `include/motech/viewport.h`
- Source: `src/viewport/viewport.c`

## Types

- `MoTechViewportRect`: Holds the origin x, y and the size w, h as floats.
- `MoTechNormRect`: Holds the origin x, y and the size w, h as fractions of the surface.
- `MoTechNormInsets`: Holds the four normalized insets.
- `MoTechViewportOrientation`: Names whether a surface is wider than tall, taller than wide or square.
- `MoTechViewportSize`: Holds the width and the height.
- `MoTechViewportLimit`: Holds the longest side and the most pixels.
- `MoTechViewportPixels`: Holds the corner px_x, px_y and the size px_w, px_h.
- `MoTechViewportLastRow`: Names a row at the left, the middle or the right, or one whose cells share its width.
- `MoTechViewportGridSpec`: Holds the area to cut, the views, the shape a cell aims for, a fixed number of columns or 0 to choose it by that shape, the last row and whether a tie goes to more columns.
- `MoTechViewportGridLayout`: Holds the area, the views, the grid and the cells of its last row.
- `MoTechViewportCell`: Holds the scissor, which is the viewport too, the aspect of those exact pixels and the place in the grid.
- `MoTechSubViewport`: Holds the viewport, which may hang over the target while its panel slides, the scissor, which is the part on the target, and the aspect of the viewport.
- `MoTechSubViewportCamera`: Holds the panel as fractions of the picture, from its top left, and the picture aspect.
- `MoTechSubViewportFit`: Holds the four factors, with clip y up.
- `MoTechBayPhase`: Names a bay that was never stepped, one that wants nothing, one that wants content and has none to show, one that holds the content before it and one that shows what it wants.
- `MoTechBayContent`: Holds an id, the camera and the pull back. An id of 0 wants nothing, as an empty seat.
- `MoTechViewportBay`: Holds the phase and the content that the bay shows.

## Functions

- `motech_viewport_aspect`: Writes width divided by height.
- `motech_viewport_orientation`: Writes whether the size is wide, tall or square.
- `motech_viewport_width_for`: Writes height times aspect.
- `motech_viewport_height_for`: Writes width divided by aspect.
- `motech_viewport_unit`: Writes the smaller of width and height.
- `motech_viewport_fit`: Writes the fitted rectangle in surface units.
- `motech_viewport_clamp`: Writes the size unchanged when it fits. Otherwise it writes the same shape at the largest scale, rounded down, whose sides are at most max_side and whose pixels are at most max_pixels.
- `motech_viewport_resolve`: Scales x and w by the width and y and h by the height.
- `motech_viewport_normalize`: Divides x and w by the width and y and h by the height.
- `motech_viewport_safe_insets`: Writes the same normalized fraction on all four sides.
- `motech_viewport_inset`: Writes the rectangle left inside the insets, in surface units.
- `motech_viewport_flip_y`: Writes target_h minus px_y minus px_h.
- `motech_viewport_cover`: Writes the pixels whose center lies in the view, which are those a fill of it draws. An edge is read to 1/256 of a pixel, so float rounding never moves one that two views share.
- `motech_viewport_grid_plan`: Writes the grid whose cells come nearest to cell_aspect, or the one with the columns asked for.
- `motech_viewport_grid_cell`: Writes the pixels, the aspect and the place of the view.
- `motech_viewport_grid_fill`: Writes count cells in the order of their index.
- `motech_viewport_subview_resolve`: Rounds each edge of the bay to the nearest pixel and cuts the scissor to the target.
- `motech_viewport_embed_fit`: Writes the fit that puts the center of the panel on the center of the bay, as large as the bay allows, with one scale for both axes in pixels.
- `motech_viewport_embed_pull_back`: Shrinks the picture by scale around the point that lies anchor bay heights below the top of the bay, in the middle of its width.
- `motech_viewport_embed_project`: Writes the projection with clip x and y scaled and moved. Depth and w stay as they are.
- `motech_viewport_bay_step`: Shows the wanted content in the frame it is ready. Until then it keeps the content before it. Writes the id that left the bay to released, or 0.
- `motech_viewport_bays_ready`: Writes true when no bay is MOTECH_BAY_UNSET or MOTECH_BAY_PENDING.

---

## Related

- Module: `viewport`
- Uses:
  - [status](../../include/motech/status.md)
- Used By:
  - [conformance_timing](../core/conformance_timing.md)
  - [pointer](../pointer/pointer.md)
  - [touch](../touch/touch.md)
