<!-- motech:generated, do not edit by hand -->
[Prev](../touch/touch.md) | [Up](../../Home.md) | [Next](font.md)

# extract_screen

The opening extraction screen: a pure black surface, one slim loading bar, one plain line under it, an append only list of steps and the MoTech wordmark in the bottom right corner. The fonts of the game are extracted first, then the screen pauses and swaps the font and the bar color in one step. It holds no game data, reads no file and draws nothing: a host draws the frame it returns. A caller MUST check the status of a call before it reads an output.

- Module: `ui`
- Header: `include/motech/extract_screen.h`
- Source: `src/ui/extract_screen.c`

## Types

- `MoTechExtractColor`: Holds red, green, blue and alpha from 0 to 1.
- `MoTechExtractTheme`: Holds the id the host gave a font, the color of the bar and of the prompt and whether the font has capitals only.
- `MoTechExtractSounds`: Holds the call that starts the dismiss whoosh and what it is called with.
- `MoTechExtractPhase`: Names the step: finding fonts, the pause, the ROMs, the wait for a press, the whoosh and gone.
- `MoTechExtractActivity`: Names the word the line under the bar starts with.
- `MoTechExtractProgress`: Holds the activity, the file, the count, the write rate in MB a second and the part of the whole work that is done.
- `MoTechExtractSummary`: Holds the number of assets, their bytes and the seconds it took.
- `MoTechExtractScreen`: Holds the phase, the theme on screen, the theme that waits for the swap, the sound of the game, the rows of the ROMs, the line under the bar, the bar and the two clocks.
- `MoTechExtractLine`: Holds the pen x, the baseline, the font size, the color and the text. A centered line is centered on x.
- `MoTechExtractMark`: Holds the three points of the stroke from left to right, its width and its color.
- `MoTechExtractQuad`: Holds the rectangle on the surface, the part of motech_wordmark_atlas and the color.
- `MoTechExtractFrame`: Holds the clear color, the font of all lines, the lines, the check marks, the bar and the wordmark.

## Functions

- `motech_extract_screen_init`: Sets every field of the screen.
- `motech_extract_screen_progress`: Writes the line under the bar and moves the bar.
- `motech_extract_screen_fonts_ready`: Ends the font step and starts the pause. motech_extract_screen_advance swaps the font and the accent together when the pause is over.
- `motech_extract_screen_add_rom`: Adds the row `Extracting <name>...` below the others, which are then finished.
- `motech_extract_screen_complete`: Fills the bar, writes the summary under it and shows `Press any button`.
- `motech_extract_screen_press`: On a complete screen it starts the dismiss whoosh, calls the sound of the game once and returns true.
- `motech_extract_screen_advance`: Swaps the theme after MOTECH_EXTRACT_PAUSE_SECONDS and ends the whoosh after MOTECH_EXTRACT_DISMISS_SECONDS in MOTECH_EXTRACT_DISMISSED, when the game boots.
- `motech_extract_screen_frame`: Fills out with what the host draws now. The layout scales evenly and is centered, the wordmark hangs on the bottom right corner and the whoosh sweeps all of it off to the left while it fades.

---

## Related

- Module: `ui`
- Uses:
  - [status](../../include/motech/status.md)
  - [text](../core/text.md)
  - [ui](ui.md)
  - [wordmark](wordmark.md)
- Used By: none
