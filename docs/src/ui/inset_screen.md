<!-- motech:generated, do not edit by hand -->
[Prev](font_data.md) | [Up](../../Home.md) | [Next](powered_by.md)

# inset_screen

The inset screen: a black panel over the dimmed picture of a game, with the badge of MoTech in its top right corner and the release of the game in its top left one, a list that scrolls, a bar, one line of text and a row of buttons of plain text. It holds the focus and lays out the picture. It knows nothing of what a list means, reads no file and draws nothing: a host draws the frame over its own picture. A caller MUST check the status of a call before it reads an output. Every text is in the built in font, so the panel looks the same in each game. A byte the font lacks reads as a question mark and a text that is too wide ends in three dots.

- Module: `ui`
- Header: `include/motech/inset_screen.h`
- Source: `src/ui/inset_screen.c`

## Types

- `MoTechInsetMark`: Names a row with no box, an empty box and a filled one.
- `MoTechInsetRow`: Holds the text at the left, the note at the right, the box and whether the row is grey, as one that nothing can be done with.
- `MoTechInsetView`: Holds the title, the place under it, the line over the buttons, the buttons, the number of rows, the call that fills one, how far the bar is and the release version of the game.
- `MoTechInsetPart`: Names nothing, a row of the list and a button.
- `MoTechInsetTarget`: Holds the part and the index in the whole list or among the buttons.
- `MoTechInset`: Holds what has the focus and the first row in sight.
- `MoTechInsetInput`: Names the four directions, a page of rows either way, accept and back.
- `MoTechInsetFill`: Holds the place on the surface and the color.
- `MoTechInsetHit`: Holds the rectangle on the surface and what it is.
- `MoTechInsetFrame`: Holds the flat rectangles from back to front, then the lines and the wordmark over them. The first rectangle dims the whole picture of the game.

## Functions

- `motech_inset_focus`: Moves the focus and scrolls until a focused row is in sight.
- `motech_inset_settle`: Moves a focus that is past the end to the last row or button, and one on a list that is empty to the first button.
- `motech_inset_move`: Up and down go through the rows and from the last one to the buttons and back. Left and right go along the buttons. A page goes as many rows as stand in the panel.
- `motech_inset_scroll`: Moves the first row in sight down for a number above 0. A focused row that leaves the panel takes the focus to the nearest one in sight.
- `motech_inset_frame`: Fills out with what the host draws now. Everything scales evenly and the panel stands in the middle of the surface. Sizes are for a 1280 by 720 surface. A surface taller than wide takes them from 720 by 1280, as motech/extract_screen.h does: the panel is then narrow and high, each note stands under its label and the buttons stand in the middle.
- `motech_inset_hit`: Returns the row or the button at a point of the surface.

---

## Related

- Module: `ui`
- Uses:
  - [safety](../../include/motech/safety.md)
  - [status](../../include/motech/status.md)
  - [extract_screen](extract_screen.md)
  - [font](font.md)
  - [ui](ui.md)
- Used By:
  - [installer](../installer/installer.md)
