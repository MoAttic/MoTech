<!-- motech:generated, do not edit by hand -->
[Prev](extract_packs.md) | [Up](../../Home.md) | [Next](font.md)

# extract_screen

The opening extraction screen: white and grey on pure black, a loading bar across the bottom, one small plain line under it, a centered list of the ROMs, the prompt in the middle and a small `POWERED BY` beside the MoTech wordmark in the top right corner, with the release version of the game in the top left corner opposite it. The fonts of the game are extracted first, then the screen pauses and swaps the font. It holds no game data, reads no file and draws nothing: a host draws the frame it returns. A caller MUST check the status of a call before it reads an output. One screen from the first picture to the press: there is no second loading screen. The font swap changes the font of the lines in place. The bar, the wordmark and the place, size, alignment and color of every line stay as they were. A host MUST settle the size of its surface before the first picture and MUST NOT open, close or resize a window for the swap. The screen also tells how the packs stand. A failed pack adds rows that name what is missing or corrupt, and its prompt tells what a press does: exit after an essential pack failed, continue after an optional one failed. Those calls are in motech/extract_packs.h.

- Module: `ui`
- Header: `include/motech/extract_screen.h`
- Source: `src/ui/extract_screen.c`

## Types

- `MoTechExtractColor`: Holds red, green, blue and alpha from 0 to 1.
- `MoTechExtractTheme`: Holds the id the host gave a font and whether the font has capitals only.
- `MoTechExtractSounds`: Holds the call that starts the dismiss sweep sound and what it is called with.
- `MoTechExtractPhase`: Names the step: finding fonts, the pause, the ROMs, the wait for a press and gone.
- `MoTechExtractActivity`: Names the word the line under the bar starts with.
- `MoTechExtractProgress`: Holds the activity, the file, the count, the write rate in MB a second and the part of the whole work that is done.
- `MoTechExtractSummary`: Holds the number of assets, their bytes and the seconds it took.
- `MoTechExtractRow`: Names the outcome: still at work, done, failed and refused, a detail of the failure above it, or a fault that the next row repairs.
- `MoTechExtractPress`: Tells a press the screen did not take from one that continues into the game and one that exits it.
- `MoTechExtractScreen`: Holds the phase, the theme on screen, the theme that waits for the swap, the sound of the game, the slots, the rows and their outcomes, the failed packs and the ROMs not found, the line under the bar, whether that line is the last word, the bar, the clock of the pause and the release version of the game.
- `MoTechExtractAlign`: Names the part of the line that stands on x: its center, its right end or its left end.
- `MoTechExtractLine`: Holds the anchor x, the baseline, the font size, the alignment, whether a check mark follows the text, the color and the text.
- `MoTechExtractPlacement`: Holds the x of the pen for the text and the quad of the check mark.
- `MoTechExtractQuad`: Holds the rectangle on the surface, the part of motech_wordmark_atlas and the color.
- `MoTechExtractFrame`: Holds the clear color, the font of all lines, the lines, the bar and the wordmark.

## Functions

- `motech_release_valid`: Returns true for printable ASCII that is not empty and below MOTECH_RELEASE_TEXT_CAP.
- `motech_extract_screen_init`: Sets every field of the screen. rom_slots is the number of rows the list keeps a place for, those of packs and failures included. release is the release version of the game, which every frame shows in the top left corner. The screen keeps a copy.
- `motech_extract_screen_progress`: Writes the line under the bar and moves the bar.
- `motech_extract_screen_fonts_ready`: Ends the font step and starts the pause. motech_extract_screen_advance swaps the font when the pause is over.
- `motech_extract_screen_add_rom`: Writes `Extracting <name>...` in the next slot. An active row above it is then OK: it shows `Extracting <name>` and a check mark in place of the three dots. A failed row stays failed.
- `motech_extract_screen_fail_rom`: The last row reads `Failed <name>`, or `Failed <name>: <reason>` with a reason. It has no check mark and no three dots. A null reason gives no reason. A host SHOULD keep a reason short: no row is fitted to the width of the screen.
- `motech_extract_screen_complete`: Fills the bar, finishes an active last row as OK, writes the summary under the bar and shows `Press any button`.
- `motech_extract_screen_press`: On a complete screen it ends the screen at once in MOTECH_EXTRACT_DISMISSED. It returns MOTECH_EXTRACT_PRESS_EXIT when an essential pack failed. Else it calls the sound of the game once and returns MOTECH_EXTRACT_PRESS_CONTINUE.
- `motech_extract_screen_advance`: Swaps the theme after MOTECH_EXTRACT_PAUSE_SECONDS.
- `motech_extract_screen_frame`: Fills out with what the host draws now. Everything scales evenly from a design surface of 1280 by 720, or 720 by 1280 on a surface taller than wide. The list and the prompt are centered on the surface, the bar and the line under it hang on the bottom edge across the whole width, the wordmark hangs on the top right corner and the release on the top left one, on the baseline of `POWERED BY`. A line too wide for the surface in the built in font is smaller. `POWERED BY` ends 10 design pixels left of the letters of the wordmark in every font. A dismissed screen is the clear color alone.
- `motech_extract_line_place`: Takes the width of the text in the font of the frame and gives the pen x and the check mark. The text and its check mark are aligned as one piece. The check mark and the gap before it are as wide as three dots of the built in font.

---

## Related

- Module: `ui`
- Uses:
  - [status](../../include/motech/status.md)
  - [text](../core/text.md)
  - [font](font.md)
  - [ui](ui.md)
- Used By:
  - [extract_packs](extract_packs.md)
  - [inset_screen](inset_screen.md)
