#ifndef MOTECH_EXTRACT_SCREEN_H
#define MOTECH_EXTRACT_SCREEN_H

#include <stddef.h>
#include <stdint.h>

#include "motech/status.h"
#include "motech/ui.h"

/**
 * @module The opening extraction screen: a pure black surface, one slim loading bar, one plain
 * line under it, an append only list of steps and the MoTech wordmark in the bottom right corner.
 * The fonts of the game are extracted first, then the screen pauses and swaps the font and the bar
 * color in one step. It holds no game data, reads no file and draws nothing: a host draws the
 * frame it returns. A caller MUST check the status of a call before it reads an output.
 */

/** Most ROMs in the list of one screen. */
#define MOTECH_EXTRACT_MAX_ROMS 12
/** Most lines of a frame: the font step, one per ROM, the line under the bar and the prompt. */
#define MOTECH_EXTRACT_MAX_LINES (MOTECH_EXTRACT_MAX_ROMS + 3)
/** Most check marks of a frame: the font step and one per ROM. */
#define MOTECH_EXTRACT_MAX_MARKS (MOTECH_EXTRACT_MAX_ROMS + 1)
/** Points of one check mark. */
#define MOTECH_EXTRACT_MARK_POINTS 3
/** Parts of the wordmark: the stylized m and the other letters. */
#define MOTECH_EXTRACT_WORDMARK_PARTS 2
/** Bytes of the longest line including the NUL. */
#define MOTECH_EXTRACT_TEXT_CAP 96
/** The font id of the built in font. */
#define MOTECH_EXTRACT_BUILTIN_FONT 0u

/** Seconds between the fonts being ready and the swap. */
constexpr double MOTECH_EXTRACT_PAUSE_SECONDS = 0.5;
/** Seconds of the dismiss whoosh: thirteen pictures of a thirty a second menu. */
constexpr double MOTECH_EXTRACT_DISMISS_SECONDS = 0.4333;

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
 * @behavior Holds the id the host gave a font, the color of the bar and of the prompt and whether
 * the font has capitals only.
 * @invariant The id means nothing to the screen. Every channel of the accent is in 0 to 1.
 */
typedef struct MoTechExtractTheme {
    uint32_t font;
    MoTechExtractColor accent;
    bool capitals_only;
} MoTechExtractTheme;

/**
 * The sound of a game.
 * @behavior Holds the call that starts the dismiss whoosh and what it is called with.
 * @invariant whoosh is not null. A silent game passes a call that does nothing.
 */
typedef struct MoTechExtractSounds {
    void (*whoosh)(void *user);
    void *user;
} MoTechExtractSounds;

/**
 * Where a screen stands.
 * @behavior Names the step: finding fonts, the pause, the ROMs, the wait for a press, the whoosh
 * and gone.
 * @invariant A zeroed screen is MOTECH_EXTRACT_UNSET, which every call refuses.
 */
typedef enum MoTechExtractPhase {
    MOTECH_EXTRACT_UNSET = 0,
    MOTECH_EXTRACT_FONTS,
    MOTECH_EXTRACT_PAUSE,
    MOTECH_EXTRACT_ROMS,
    MOTECH_EXTRACT_COMPLETE,
    MOTECH_EXTRACT_DISMISSING,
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
 * The state of one screen.
 * @behavior Holds the phase, the theme on screen, the theme that waits for the swap, the sound of
 * the game, the rows of the ROMs, the line under the bar, the bar and the two clocks.
 * @invariant Only the calls of this header change it. A row is never replaced or removed.
 */
typedef struct MoTechExtractScreen {
    MoTechExtractPhase phase;
    MoTechExtractTheme theme, next;
    MoTechExtractSounds sounds;
    size_t rom_count;
    char roms[MOTECH_EXTRACT_MAX_ROMS][MOTECH_EXTRACT_TEXT_CAP];
    char status[MOTECH_EXTRACT_TEXT_CAP];
    float fraction;
    double paused;
    MoTechUiTransition dismiss;
} MoTechExtractScreen;

/**
 * One line of a frame.
 * @behavior Holds the pen x, the baseline, the font size, the color and the text. A centered line
 * is centered on x.
 * @invariant The text is printable ASCII. The host draws it in the font of the frame.
 */
typedef struct MoTechExtractLine {
    float x, baseline_y, size;
    bool centered;
    MoTechExtractColor color;
    char text[MOTECH_EXTRACT_TEXT_CAP];
} MoTechExtractLine;

/**
 * The check mark of a finished row.
 * @behavior Holds the three points of the stroke from left to right, its width and its color.
 * @invariant The host draws two segments, from point 0 to 1 and from 1 to 2.
 */
typedef struct MoTechExtractMark {
    float x[MOTECH_EXTRACT_MARK_POINTS], y[MOTECH_EXTRACT_MARK_POINTS];
    float width;
    MoTechExtractColor color;
} MoTechExtractMark;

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
 * @behavior Holds the clear color, the font of all lines, the lines, the check marks, the bar and
 * the wordmark.
 * @invariant The clear color is black. The bar is two flat rectangles: the track and on it the
 * fill. Nothing else is on the screen.
 */
typedef struct MoTechExtractFrame {
    MoTechExtractColor background;
    uint32_t font;
    size_t line_count;
    MoTechExtractLine lines[MOTECH_EXTRACT_MAX_LINES];
    size_t mark_count;
    MoTechExtractMark marks[MOTECH_EXTRACT_MAX_MARKS];
    MoTechRect track, fill;
    MoTechExtractColor track_color, fill_color;
    MoTechExtractQuad wordmark[MOTECH_EXTRACT_WORDMARK_PARTS];
} MoTechExtractFrame;

/**
 * Starts a screen at the font step in the built in font with a white bar.
 * @behavior Sets every field of the screen.
 * @invariant Leaves the screen unchanged on failure: MOTECH_ERR_INVALID for a null screen and
 * MOTECH_ERR_CONTRACT for a null whoosh.
 */
[[nodiscard]] int motech_extract_screen_init(MoTechExtractScreen *screen,
                                             MoTechExtractSounds sounds);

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
 * and the accent together when the pause is over.
 * @invariant Leaves the screen unchanged on failure: MOTECH_ERR_INVALID outside FONTS, for a null
 * argument or an accent channel outside 0 to 1.
 */
[[nodiscard]] int motech_extract_screen_fonts_ready(MoTechExtractScreen *screen,
                                                    const MoTechExtractTheme *theme);

/**
 * Appends a ROM to the list.
 * @behavior Adds the row `Extracting <name>...` below the others, which are then finished.
 * @invariant Leaves the screen unchanged on failure: MOTECH_ERR_FULL with
 * MOTECH_EXTRACT_MAX_ROMS rows, MOTECH_ERR_INVALID outside ROMS and for a name that is null,
 * empty or not printable ASCII.
 */
[[nodiscard]] int motech_extract_screen_add_rom(MoTechExtractScreen *screen, const char *name);

/**
 * Ends the extraction.
 * @behavior Fills the bar, writes the summary under it and shows `Press any button`.
 * @invariant Leaves the screen unchanged on failure: MOTECH_ERR_INVALID outside ROMS, with no
 * ROM in the list, for a null argument or seconds that are negative or not finite.
 */
[[nodiscard]] int motech_extract_screen_complete(MoTechExtractScreen *screen,
                                                 const MoTechExtractSummary *summary);

/**
 * Takes a press of any button.
 * @behavior On a complete screen it starts the dismiss whoosh, calls the sound of the game once
 * and returns true.
 * @invariant Returns false and changes nothing in every other phase and for a null screen.
 */
bool motech_extract_screen_press(MoTechExtractScreen *screen);

/**
 * Advances the pause and the whoosh by elapsed seconds.
 * @behavior Swaps the theme after MOTECH_EXTRACT_PAUSE_SECONDS and ends the whoosh after
 * MOTECH_EXTRACT_DISMISS_SECONDS in MOTECH_EXTRACT_DISMISSED, when the game boots.
 * @invariant Returns MOTECH_ERR_INVALID and changes nothing for a null or unset screen and a dt
 * that is negative or NaN.
 */
[[nodiscard]] int motech_extract_screen_advance(MoTechExtractScreen *screen, double dt);

/**
 * Lays out the picture of a screen on a surface.
 * @behavior Fills out with what the host draws now. The layout scales evenly and is centered, the
 * wordmark hangs on the bottom right corner and the whoosh sweeps all of it off to the left while
 * it fades.
 * @invariant Leaves out unchanged on failure: MOTECH_ERR_INVALID for a null or unset screen, a
 * null out, or a width or a height that is not finite and positive. No row leaves the list: many
 * rows stand closer and smaller.
 */
[[nodiscard]] int motech_extract_screen_frame(const MoTechExtractScreen *screen, float width,
                                              float height, MoTechExtractFrame *out);

#endif
