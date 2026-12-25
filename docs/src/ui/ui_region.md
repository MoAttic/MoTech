<!-- motech:generated, do not edit by hand -->
[Prev](ui.md) | [Up](../../Home.md) | [Next](ui_screen.md)

# ui_region

Whole screen 9 rect UI regions: four borders cut a surface into corners, edges and a center, each region places its content by a policy and a grid of slots widens evenly on both sides. All sizes are surface units, so no screen shape is assumed. A caller MUST check the status of a call before it reads an output.

- Module: `ui`
- Header: `include/motech/ui_region.h`
- Source: `src/ui/ui_region.c`

## Types

- `MoTechUiRegion`: Names one of the nine parts of a screen.
- `MoTechUiRegionPolicy`: FIXED keeps the content size and shrinks it evenly only when it does not fit. REPEAT tiles whole copies of it. FILL scales it evenly to the largest size that fits. STRETCH gives it the whole region and ignores its shape.
- `MoTechUiRegionContent`: Holds the policy and the natural width and height of the content.
- `MoTechUiRegionGrid`: Holds the slot size, the gap between slots and the fewest columns and rows.
- `MoTechUiRegionSlots`: Holds the first rectangle, the distance from one slot to the next on each axis and the number of columns and rows.

## Functions

- `motech_ui_region_layout`: Writes the nine rectangles that the borders cut from a width by height surface, so the edges and the center take all the room that a wider or taller surface adds.
- `motech_ui_region_place`: Writes where the policy puts the content in the cell. FIXED and FILL hug the screen edge of the region and center along the other axes. REPEAT centers its block of copies.
- `motech_ui_region_grid`: Writes a centered run of slots that starts at the fewest columns and rows and adds one on each side of an axis while both fit. A grid whose fewest slots do not fit shrinks evenly.
- `motech_ui_region_slot`: Writes the rectangle at the column and the row, counted from the first.

---

## Related

- Module: `ui`
- Uses:
  - [status](../../include/motech/status.md)
  - [ui](ui.md)
- Used By:
  - [ui_screen](ui_screen.md)
