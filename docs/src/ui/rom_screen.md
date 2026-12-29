<!-- motech:generated, do not edit by hand -->
[Prev](font_data.md) | [Up](../../Home.md) | [Next](ui.md)

# rom_screen

The terminal style ROM loader screen: the MoTech wordmark, brief copy and the platform, game, region, revision and format codes that the caller accepts. The codes are content of the game, so the engine has none of its own. It lays out text for the built in font and draws nothing, reads no file and holds no ROM bytes. A caller MUST check the status of a call before it reads an output.

- Module: `ui`
- Header: `include/motech/rom_screen.h`
- Source: `src/ui/rom_screen.c`

## Types

- `MoTechRomKind`: Names which field of a ROM identity a code belongs to.
- `MoTechRomCode`: Holds the code as a header or a file name spells it and a label that explains it.
- `MoTechRomCodeTable`: Lists the codes in the order the screen shows them.
- `MoTechRomCatalog`: Holds one table per kind, indexed by MoTechRomKind.
- `MoTechRomLineRole`: Names the part of the screen a line belongs to, so a host can color it.
- `MoTechRomLine`: Holds the role, the pen start x, the baseline, the font size and the text.
- `MoTechRomScreen`: Holds the safe rectangle, the lines from top to bottom and the cursor block that follows the prompt.
- `MoTechRomBlink`: Holds the seconds passed in the current blink period.

## Functions

- `motech_rom_catalog_check`: Returns MOTECH_OK for a catalog that holds to the invariants of its types.
- `motech_rom_code_find`: Copies the entry of the kind whose code equals the text into out, matching case.
- `motech_rom_screen_layout`: Fills out with the lines at the largest font size that keeps all of them inside the safe rectangle of the surface, aligned to its top left corner.
- `motech_rom_blink_advance`: Adds dt seconds to the phase and wraps it at the blink period.
- `motech_rom_blink_visible`: Returns true in the first half of the blink period.

---

## Related

- Module: `ui`
- Uses:
  - [safety](../../include/motech/safety.md)
  - [status](../../include/motech/status.md)
  - [font](font.md)
  - [ui](ui.md)
- Used By: none
