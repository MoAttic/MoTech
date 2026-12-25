[Up](Home)

# UI Regions

`motech/ui_region.h` lays a whole screen out as nine regions. It draws nothing. All sizes are surface units, so a caller derives them from the surface (`motech/viewport.h`) and no screen shape is assumed.

Call reference: [ui_region](src/ui/ui_region.md). Related: [rom_screen](src/ui/rom_screen.md), [Tenets](Tenets).

## Regions

`motech_ui_region_layout` takes the surface size and four borders and writes nine rectangles, row by row from the top left. Corners take the border sizes. Edges and the center take the rest, so a wider surface widens the middle column and a taller one the middle row. Borders that do not fit shrink together.

## Policies

`motech_ui_region_place` puts content of a natural size into one region.

- `FIXED`: the natural size. It shrinks evenly only when it does not fit.
- `REPEAT`: as many whole copies as fit, as one centered block. One copy shrinks to fit.
- `FILL`: the largest size of the same shape that fits.
- `STRETCH`: the whole region. The shape may change.

A single `FIXED` or `FILL` copy hugs the screen edge of its region: the top left region puts it top left, the top region puts it top center and the center region centers it.

## Widening Grid

`motech_ui_region_grid` centers a grid of equal slots in any rectangle. It starts at `min_columns` by `min_rows` and adds one column on each side at once, so the grid stays symmetric and its column parity never changes. Rows grow the same way. When the fewest slots do not fit, slots and gaps shrink evenly.

`motech_ui_region_slot` reads one rectangle of a grid or of a placement.

## Refusals

Every call returns a status and leaves its output unchanged on failure. A size that is not finite or not usable is `MOTECH_ERR_INVALID`. More than `MOTECH_UI_REGION_MAX_SLOTS` slots on one axis is `MOTECH_ERR_FULL`. An empty region is not a failure: it gives a run of 0 columns and 0 rows.
