<!-- motech:generated, do not edit by hand -->
[Prev](ui_region.md) | [Up](../../Home.md) | [Next](../viewport/viewport.md)

# ui_screen

Declarative screen types: each states its 9 rect frame, its content slots, its page durations and its enter and exit sound cues. Borders, paddings and content sizes are fractions of the shorter side of the frame, so a wider or taller surface never changes a shape. A caller MUST check the status of a call before it reads an output.

- Module: `ui`
- Header: `include/motech/ui_screen.h`
- Source: `src/ui/ui_screen.c`

## Types

- `MoTechUiFraming`: SURFACE frames the whole surface, SAFE the safe rectangle and COLUMN the center column of at most max_aspect.
- `MoTechUiScreenSlot`: Names the region that bounds and anchors the content, the padding inside the region and the policy and natural size of the content.
- `MoTechUiScreenType`: Holds the frame, the slots, the page durations in seconds and the two sound cue ids.
- `MoTechUiScreenLayout`: Holds the frame, its shorter side and its nine parts in the order of MoTechUiRegion.

## Functions

- `motech_ui_screen_check`: Returns MOTECH_OK for a type that every call here accepts.
- `motech_ui_screen_resolve`: Writes the frame, its unit and the nine parts that the borders cut from it.
- `motech_ui_screen_slot`: Writes the run that the slot's policy puts in its padded region.
- `motech_ui_screen_cue`: Returns the enter cue when a page turns toward shown and the exit cue when it turns toward shut.
- `motech_ui_screen_open`: Does motech_ui_page_open and returns the cue to play.
- `motech_ui_screen_close`: Does motech_ui_page_close and returns the cue to play.

---

## Related

- Module: `ui`
- Uses:
  - [safety](../../include/motech/safety.md)
  - [status](../../include/motech/status.md)
  - [ui](ui.md)
  - [ui_region](ui_region.md)
- Used By: none
