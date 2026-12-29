#ifndef MOTECH_ROM_SCREEN_H
#define MOTECH_ROM_SCREEN_H

#include <stddef.h>

#include "motech/safety.h"
#include "motech/status.h"
#include "motech/ui.h"

/**
 * @module The terminal style ROM loader screen: the MoTech wordmark, brief copy and the platform,
 * game, region, revision and format codes that the caller accepts. The codes are content of the
 * game, so the engine has none of its own. It lays out text for the built in font and draws
 * nothing, reads no file and holds no ROM bytes. A caller MUST check the status of a call before it
 * reads an output.
 */

/** Bytes of the longest code including the NUL. */
#define MOTECH_ROM_CODE_CAP 8
/** Bytes of the longest screen line including the NUL. */
#define MOTECH_ROM_LINE_CAP 64
/** Lines of the screen: the wordmark, two of copy, one per code kind and the prompt. */
#define MOTECH_ROM_SCREEN_LINES 9

/**
 * The kind of a ROM code.
 * @behavior Names which field of a ROM identity a code belongs to.
 * @invariant MOTECH_ROM_PLATFORM is 0 and MOTECH_ROM_KIND_COUNT is the number of kinds.
 */
typedef enum MoTechRomKind {
    MOTECH_ROM_PLATFORM = 0,
    MOTECH_ROM_GAME,
    MOTECH_ROM_REGION,
    MOTECH_ROM_REVISION,
    MOTECH_ROM_FORMAT,
    MOTECH_ROM_KIND_COUNT
} MoTechRomKind;

/**
 * One accepted code.
 * @behavior Holds the code as a header or a file name spells it and a label that explains it.
 * @invariant Both strings are read only and not empty. The code is printable ASCII and shorter than
 * MOTECH_ROM_CODE_CAP bytes.
 */
typedef struct MoTechRomCode {
    const char *code;
    const char *label;
} MoTechRomCode;

/**
 * The accepted codes of one kind.
 * @behavior Lists the codes in the order the screen shows them.
 * @invariant count is above 0, no code stands twice and the screen line of the codes is shorter
 * than MOTECH_ROM_LINE_CAP bytes. The array belongs to the caller and outlives the calls.
 */
typedef struct MoTechRomCodeTable {
    const MoTechRomCode *codes MOTECH_COUNTED_BY(count);
    size_t count;
} MoTechRomCodeTable;

/**
 * The accepted codes of one game.
 * @behavior Holds one table per kind, indexed by MoTechRomKind.
 * @invariant Every kind has a table. A zeroed value is not a catalog.
 */
typedef struct MoTechRomCatalog {
    MoTechRomCodeTable tables[MOTECH_ROM_KIND_COUNT];
} MoTechRomCatalog;

/**
 * Checks the codes of a game.
 * @behavior Returns MOTECH_OK for a catalog that holds to the invariants of its types.
 * @invariant Returns MOTECH_ERR_FULL for a code line that does not fit and MOTECH_ERR_INVALID for
 * any other fault, a null catalog included.
 */
[[nodiscard]] int motech_rom_catalog_check(const MoTechRomCatalog *catalog);

/**
 * Looks up a code by its spelling.
 * @behavior Copies the entry of the kind whose code equals the text into out, matching case.
 * @invariant Leaves out unchanged on failure: the status of motech_rom_catalog_check for a bad
 * catalog, MOTECH_ERR_INVALID for an unknown kind, a null argument, an empty text or one of
 * MOTECH_ROM_CODE_CAP bytes or more, and MOTECH_ERR_NOT_FOUND for a text that is not in the table.
 * At most MOTECH_ROM_CODE_CAP bytes of the text are read.
 */
[[nodiscard]] int motech_rom_code_find(const MoTechRomCatalog *catalog, MoTechRomKind kind,
                                       const char *code, MoTechRomCode *out);

/**
 * What a screen line is for.
 * @behavior Names the part of the screen a line belongs to, so a host can color it.
 * @invariant MOTECH_ROM_LINE_LOGO is 0.
 */
typedef enum MoTechRomLineRole {
    MOTECH_ROM_LINE_LOGO = 0,
    MOTECH_ROM_LINE_COPY,
    MOTECH_ROM_LINE_CODES,
    MOTECH_ROM_LINE_PROMPT
} MoTechRomLineRole;

/**
 * One line of the screen.
 * @behavior Holds the role, the pen start x, the baseline, the font size and the text.
 * @invariant The text is printable ASCII, so motech_font_layout accepts it as it stands.
 */
typedef struct MoTechRomLine {
    MoTechRomLineRole role;
    float x, baseline_y, size;
    char text[MOTECH_ROM_LINE_CAP];
} MoTechRomLine;

/**
 * The laid out screen.
 * @behavior Holds the safe rectangle, the lines from top to bottom and the cursor block that
 * follows the prompt.
 * @invariant Every line and the cursor lie inside the safe rectangle, within float rounding.
 */
typedef struct MoTechRomScreen {
    MoTechRect safe;
    MoTechRect cursor;
    MoTechRomLine lines[MOTECH_ROM_SCREEN_LINES];
} MoTechRomScreen;

/**
 * Lays out the screen for a surface.
 * @behavior Fills out with the lines at the largest font size that keeps all of them inside the
 * safe rectangle of the surface, aligned to its top left corner.
 * @invariant Leaves out unchanged on failure: the status of motech_rom_catalog_check for a bad
 * catalog, and MOTECH_ERR_INVALID for a width or a height that is not finite and positive, a
 * surface so small that the font units lose float precision, or a null out.
 */
[[nodiscard]] int motech_rom_screen_layout(const MoTechRomCatalog *catalog, float width,
                                           float height, MoTechRomScreen *out);

/**
 * The blink of the prompt cursor.
 * @behavior Holds the seconds passed in the current blink period.
 * @invariant A zeroed value starts a period with the cursor shown.
 */
typedef struct MoTechRomBlink {
    double phase;
} MoTechRomBlink;

/**
 * Advances the blink by elapsed time.
 * @behavior Adds dt seconds to the phase and wraps it at the blink period.
 * @invariant The blink does not depend on the refresh rate. Returns MOTECH_ERR_INVALID and leaves
 * the blink unchanged for a null blink, a dt that is negative or not finite, or a phase that is
 * not inside the period.
 */
[[nodiscard]] int motech_rom_blink_advance(MoTechRomBlink *blink, double dt);

/**
 * Tells whether the cursor shows.
 * @behavior Returns true in the first half of the blink period.
 * @invariant Returns false for a null blink or a phase that is not inside the period.
 */
[[nodiscard]] bool motech_rom_blink_visible(const MoTechRomBlink *blink);

#endif
