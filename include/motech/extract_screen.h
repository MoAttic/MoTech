#ifndef MOTECH_EXTRACT_SCREEN_H
#define MOTECH_EXTRACT_SCREEN_H

#include <stddef.h>
#include <stdint.h>

#include "motech/font.h"
#include "motech/status.h"
#include "motech/ui.h"

/**
 * @module The opening extraction screen: white and grey on pure black, a loading bar across the
 * bottom, one small plain line under it, a centered list of the ROMs, the prompt in the middle and
 * a small `POWERED BY` beside the MoTech wordmark in the top right corner, with the release version
 * of the game in the top left corner opposite it. The fonts of the game
 * are extracted first, then the screen pauses and swaps the font. It holds no game data, reads no
 * file and draws nothing: a host draws the frame it returns. A caller MUST check the status of a
 * call before it reads an output.
 *
 * One screen from the first picture to the press: there is no second loading screen. The font swap
 * changes the font of the lines in place. The bar, the wordmark and the place, size, alignment and
 * color of every line stay as they were. A host MUST settle the size of its surface before the
 * first picture and MUST NOT open, close or resize a window for the swap.
 *
 * The screen also tells how the packs stand. A failed pack adds rows that name what is missing or
 * corrupt, and its prompt tells what a press does: exit after an essential pack failed, continue
 * after an optional one failed. Those calls are in motech/extract_packs.h.
 */

/** Most rows in the list of one screen: ROMs, packs and what they lack. */
#define MOTECH_EXTRACT_MAX_ROMS 12
/** Most lines of a frame: one per row, the line under the bar, the prompt, `POWERED BY` and the
 * release. */
#define MOTECH_EXTRACT_MAX_LINES (MOTECH_EXTRACT_MAX_ROMS + 4)
/** Bytes of the longest release version including the NUL. */
#define MOTECH_RELEASE_TEXT_CAP 32
/** Parts of the wordmark: the stylized m and the other letters. */
#define MOTECH_EXTRACT_WORDMARK_PARTS 2
/** Bytes of the longest line including the NUL. */
#define MOTECH_EXTRACT_TEXT_CAP 96
/** The font id of the built in font. */
#define MOTECH_EXTRACT_BUILTIN_FONT 0u

/** Seconds between the fonts being ready and the swap. */
constexpr double MOTECH_EXTRACT_PAUSE_SECONDS = 0.5;

/**
 * A color of a part of the screen with its own alpha.
 * @behavior Holds red, green, blue and alpha from 0 to 1.
 * @invariant The color is not premultiplied.
 */
typedef struct MoTechExtractColor {
    float r, g, b, a;
} MoTechExtractColor;

/**
 * The look of a game on this screen.
 * @behavior Holds the id the host gave a font and whether the font has capitals only.
 * @invariant The id means nothing to the screen. A game gives no color.
 */
typedef struct MoTechExtractTheme {
    uint32_t font;
    bool capitals_only;
} MoTechExtractTheme;

/**
 * The sound of a game.
 * @behavior Holds the call that starts the dismiss sweep sound and what it is called with.
 * @invariant whoosh is not null. A silent game passes a call that does nothing.
 */
typedef struct MoTechExtractSounds {
    void (*whoosh)(void *user);
    void *user;
} MoTechExtractSounds;

/**
 * Where a screen stands.
 * @behavior Names the step: finding fonts, the pause, the ROMs, the wait for a press
 * and gone.
 * @invariant A zeroed screen is MOTECH_EXTRACT_UNSET, which every call refuses.
 */
typedef enum MoTechExtractPhase {
    MOTECH_EXTRACT_UNSET = 0,
    MOTECH_EXTRACT_FONTS,
    MOTECH_EXTRACT_PAUSE,
    MOTECH_EXTRACT_ROMS,
    MOTECH_EXTRACT_COMPLETE,
    MOTECH_EXTRACT_DISMISSED
} MoTechExtractPhase;

/**
 * What the loader is doing.
 * @behavior Names the word the line under the bar starts with.
 * @invariant MOTECH_EXTRACT_READING is 0.
 */
typedef enum MoTechExtractActivity {
    MOTECH_EXTRACT_READING = 0,
    MOTECH_EXTRACT_UNPACKING,
    MOTECH_EXTRACT_WRITING,
    MOTECH_EXTRACT_CHECKING,
    MOTECH_EXTRACT_INDEXING,
    MOTECH_EXTRACT_ACTIVITY_COUNT
} MoTechExtractActivity;

/**
 * One report of the loader.
 * @behavior Holds the activity, the file, the count, the write rate in MB a second and the part of
 * the whole work that is done.
 * @invariant WRITING has a file and a rate and no count. INDEXING has a count and no file. Every
 * other activity has a file and a count. A field an activity has not is 0 or null. A file is
 * printable ASCII, total is above 0 for a count, done is at most total and fraction is in 0 to 1.
 */
typedef struct MoTechExtractProgress {
    MoTechExtractActivity activity;
    const char *file;
    uint32_t done, total;
    double rate;
    float fraction;
} MoTechExtractProgress;

/**
 * The result of an extraction.
 * @behavior Holds the number of assets, their bytes and the seconds it took.
 * @invariant seconds is finite and not below 0.
 */
typedef struct MoTechExtractSummary {
    uint32_t assets;
    uint64_t bytes;
    double seconds;
} MoTechExtractSummary;

/**
 * Where a row stands.
 * @behavior Names the outcome: still at work, done, failed and refused, a detail of the failure
 * above it, or a fault that the next row repairs.
 * @invariant MOTECH_EXTRACT_ROW_ACTIVE is 0. Only an OK row has a check mark.
 */
typedef enum MoTechExtractRow {
    MOTECH_EXTRACT_ROW_ACTIVE = 0,
    MOTECH_EXTRACT_ROW_OK,
    MOTECH_EXTRACT_ROW_FAILED,
    MOTECH_EXTRACT_ROW_DETAIL,
    MOTECH_EXTRACT_ROW_REPAIR
} MoTechExtractRow;

/**
 * What a press of any button did.
 * @behavior Tells a press the screen did not take from one that continues into the game and one
 * that exits it.
 * @invariant MOTECH_EXTRACT_PRESS_NONE is 0. A host MUST end the game on MOTECH_EXTRACT_PRESS_EXIT.
 */
typedef enum MoTechExtractPress {
    MOTECH_EXTRACT_PRESS_NONE = 0,
    MOTECH_EXTRACT_PRESS_CONTINUE,
    MOTECH_EXTRACT_PRESS_EXIT
} MoTechExtractPress;

/**
 * The state of one screen.
 * @behavior Holds the phase, the theme on screen, the theme that waits for the swap, the sound of
 * the game, the slots, the rows and their outcomes, the failed packs and the ROMs not found, the
 * line under the bar, whether that line is the last word, the bar, the clock of the pause and the
 * release version of the game.
 * @invariant Only the calls of this header change it. A row is never replaced or removed.
 */
typedef struct MoTechExtractScreen {
    MoTechExtractPhase phase;
    MoTechExtractTheme theme, next;
    MoTechExtractSounds sounds;
    size_t rom_slots, rom_count;
    char roms[MOTECH_EXTRACT_MAX_ROMS][MOTECH_EXTRACT_TEXT_CAP];
    MoTechExtractRow rows[MOTECH_EXTRACT_MAX_ROMS];
    size_t failures;
    char required[MOTECH_EXTRACT_TEXT_CAP]; /* the first essential pack that failed */
    char without[MOTECH_EXTRACT_TEXT_CAP];  /* the failed packs but the last one */
    char last_without[MOTECH_EXTRACT_TEXT_CAP];
    char lost_roms[MOTECH_EXTRACT_TEXT_CAP];
    char status[MOTECH_EXTRACT_TEXT_CAP];
    bool settled;
    float fraction;
    double paused;
    char release[MOTECH_RELEASE_TEXT_CAP];
} MoTechExtractScreen;

/**
 * What the x of a line means.
 * @behavior Names the part of the line that stands on x: its center, its right end or its left end.
 * @invariant MOTECH_EXTRACT_ALIGN_CENTER is 0.
 */
typedef enum MoTechExtractAlign {
    MOTECH_EXTRACT_ALIGN_CENTER = 0,
    MOTECH_EXTRACT_ALIGN_RIGHT,
    MOTECH_EXTRACT_ALIGN_LEFT
} MoTechExtractAlign;

/**
 * One line of a frame.
 * @behavior Holds the anchor x, the baseline, the font size, the alignment, whether a check mark
 * follows the text, the color and the text.
 * @invariant The text is printable ASCII and never holds the check mark. The host draws it in the
 * font of the frame at the pen of motech_extract_line_place.
 */
typedef struct MoTechExtractLine {
    float x, baseline_y, size;
    MoTechExtractAlign align;
    bool checked;
    MoTechExtractColor color;
    char text[MOTECH_EXTRACT_TEXT_CAP];
} MoTechExtractLine;

/**
 * Where a host draws a line.
 * @behavior Holds the x of the pen for the text and the quad of the check mark.
 * @invariant The quad is a part of motech_font_atlas in every font of a frame. Its field range is
 * motech_font_sdf_range of the size of the line and its color is that of the line. A line with no
 * check mark has a zeroed quad.
 */
typedef struct MoTechExtractPlacement {
    float pen_x;
    MoTechFontQuad check;
} MoTechExtractPlacement;

/**
 * One part of the wordmark.
 * @behavior Holds the rectangle on the surface, the part of motech_wordmark_atlas and the color.
 * @invariant The texture corners are normalized to 0..1 and y grows down.
 */
typedef struct MoTechExtractQuad {
    MoTechRect dst;
    float u0, v0, u1, v1;
    MoTechExtractColor color;
} MoTechExtractQuad;

/**
 * Everything a host draws for one picture.
 * @behavior Holds the clear color, the font of all lines, the lines, the bar and the wordmark.
 * @invariant The clear color is black and every other color is white or grey. The bar is two flat
 * rectangles: the track and on it the fill. Nothing else is on the screen.
 */
typedef struct MoTechExtractFrame {
    MoTechExtractColor background;
    uint32_t font;
    size_t line_count;
    MoTechExtractLine lines[MOTECH_EXTRACT_MAX_LINES];
    MoTechRect track, fill;
    MoTechExtractColor track_color, fill_color;
    MoTechExtractQuad wordmark[MOTECH_EXTRACT_WORDMARK_PARTS];
} MoTechExtractFrame;

/**
 * Tells whether a text can stand as the release version of a screen.
 * @behavior Returns true for printable ASCII that is not empty and below MOTECH_RELEASE_TEXT_CAP.
 * @invariant A null text is no release.
 */
[[nodiscard]] bool motech_release_valid(const char *release);

/**
 * Starts a screen at the font step in the built in font.
 * @behavior Sets every field of the screen. rom_slots is the number of rows the list keeps a place
 * for, those of packs and failures included. release is the release version of the game, which every
 * frame shows in the top left corner. The screen keeps a copy.
 * @invariant Leaves the screen unchanged on failure: MOTECH_ERR_INVALID for a null screen or
 * rom_slots of 0 or above MOTECH_EXTRACT_MAX_ROMS and MOTECH_ERR_CONTRACT for a null whoosh or a
 * release that motech_release_valid refuses.
 */
[[nodiscard]] int motech_extract_screen_init(MoTechExtractScreen *screen, size_t rom_slots,
                                             MoTechExtractSounds sounds, const char *release);

/**
 * Reports what the loader is doing.
 * @behavior Writes the line under the bar and moves the bar.
 * @invariant Leaves the screen unchanged on failure: MOTECH_ERR_INVALID for a phase that is
 * neither FONTS nor ROMS, a null argument or a report that breaks the rules of its type. A line
 * that does not fit ends in three dots.
 */
[[nodiscard]] int motech_extract_screen_progress(MoTechExtractScreen *screen,
                                                 const MoTechExtractProgress *progress);

/**
 * Hands over the theme of the game once its fonts are extracted.
 * @behavior Ends the font step and starts the pause. motech_extract_screen_advance swaps the font
 * when the pause is over.
 * @invariant Leaves the screen unchanged on failure: MOTECH_ERR_INVALID outside FONTS or for a
 * null argument.
 */
[[nodiscard]] int motech_extract_screen_fonts_ready(MoTechExtractScreen *screen,
                                                    const MoTechExtractTheme *theme);

/**
 * Appends a ROM to the list.
 * @behavior Writes `Extracting <name>...` in the next slot. An active row above it is then OK: it
 * shows `Extracting <name>` and a check mark in place of the three dots. A failed row stays
 * failed.
 * @invariant Leaves the screen unchanged on failure: MOTECH_ERR_FULL with every slot taken,
 * MOTECH_ERR_INVALID once the screen is complete and for a name that is null, empty or not
 * printable ASCII.
 */
[[nodiscard]] int motech_extract_screen_add_rom(MoTechExtractScreen *screen, const char *name);

/**
 * Marks the active ROM as failed or refused.
 * @behavior The last row reads `Failed <name>`, or `Failed <name>: <reason>` with a reason. It has
 * no check mark and no three dots. A null reason gives no reason. A host SHOULD keep a reason
 * short: no row is fitted to the width of the screen.
 * @invariant Leaves the screen unchanged on failure: MOTECH_ERR_INVALID for a null or unset screen,
 * once the screen is complete, with no active row and for a reason that is empty or not printable
 * ASCII. A row that does not fit ends in three dots.
 */
[[nodiscard]] int motech_extract_screen_fail_rom(MoTechExtractScreen *screen, const char *reason);

/**
 * Ends the extraction.
 * @behavior Fills the bar, finishes an active last row as OK, writes the summary under the bar and
 * shows `Press any button`.
 * @invariant Leaves the screen unchanged on failure: MOTECH_ERR_INVALID outside ROMS, with no
 * ROM in the list, after a pack failed, which motech_extract_screen_stop ends, for a null argument
 * or seconds that are negative or not finite.
 */
[[nodiscard]] int motech_extract_screen_complete(MoTechExtractScreen *screen,
                                                 const MoTechExtractSummary *summary);

/**
 * Takes a press of any button.
 * @behavior On a complete screen it ends the screen at once in MOTECH_EXTRACT_DISMISSED. It returns
 * MOTECH_EXTRACT_PRESS_EXIT when an essential pack failed. Else it calls the sound of the game once
 * and returns MOTECH_EXTRACT_PRESS_CONTINUE.
 * @invariant Returns MOTECH_EXTRACT_PRESS_NONE and changes nothing in every other phase and for a
 * null screen. An exit has no sound, since no screen follows that it could play over.
 */
[[nodiscard]] MoTechExtractPress motech_extract_screen_press(MoTechExtractScreen *screen);

/**
 * Advances the pause by elapsed seconds.
 * @behavior Swaps the theme after MOTECH_EXTRACT_PAUSE_SECONDS.
 * @invariant The swap changes the font and the capitals of a frame and no geometry or color.
 * Returns MOTECH_ERR_INVALID and changes nothing for a null or unset screen and a dt that is
 * negative or NaN.
 */
[[nodiscard]] int motech_extract_screen_advance(MoTechExtractScreen *screen, double dt);

/**
 * Lays out the picture of a screen on a surface.
 * @behavior Fills out with what the host draws now. Everything scales evenly from a design surface
 * of 1280 by 720, or 720 by 1280 on a surface taller than wide. The list and the prompt are
 * centered on the surface, the bar and the line under it hang on the bottom edge across the whole
 * width, the wordmark hangs on the top right corner and the release on the top left one, on the
 * baseline of `POWERED BY`. A line too wide for the surface in the
 * built in font is smaller. `POWERED BY` ends 10 design pixels left of the letters of the wordmark
 * in every font. A dismissed screen is the clear color alone.
 * @invariant Leaves out unchanged on failure: MOTECH_ERR_INVALID for a null or unset screen, a
 * null out, or a width or a height that is not finite and positive. No row moves or leaves the
 * list: a list of many slots stands closer and smaller.
 */
[[nodiscard]] int motech_extract_screen_frame(const MoTechExtractScreen *screen, float width,
                                              float height, MoTechExtractFrame *out);

/**
 * Places a line once the host has measured its text.
 * @behavior Takes the width of the text in the font of the frame and gives the pen x and the check
 * mark. The text and its check mark are aligned as one piece. The check mark and the gap before it
 * are as wide as three dots of the built in font.
 * @invariant Leaves out unchanged on failure: MOTECH_ERR_INVALID for a null argument, a width that
 * is negative or not finite, an unknown alignment or a place beyond the float range.
 */
[[nodiscard]] int motech_extract_line_place(const MoTechExtractLine *line, float text_width,
                                            MoTechExtractPlacement *out);

#endif
