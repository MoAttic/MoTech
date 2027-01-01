#ifndef MOTECH_INSET_SCREEN_H
#define MOTECH_INSET_SCREEN_H

#include <stddef.h>
#include <stdint.h>

#include "motech/extract_screen.h"
#include "motech/safety.h"
#include "motech/status.h"
#include "motech/ui.h"

/**
 * @module The inset screen: a black panel over the dimmed picture of a game, with the badge of
 * MoTech in its top right corner and the release of the game in its top left one, a list that
 * scrolls, a bar, one line of text and a row of buttons of plain text. It holds the focus and lays
 * out the picture. It knows nothing of what a list means, reads no file and draws nothing: a host
 * draws the frame over its own picture. A caller MUST check the status of a call before it reads an
 * output.
 *
 * Every text is in the built in font, so the panel looks the same in each game. A byte the font
 * lacks reads as a question mark and a text that is too wide ends in three dots.
 */

/** Most rows that stand in the panel at once. */
#define MOTECH_INSET_MAX_ROWS 8
/** Most buttons under the list. */
#define MOTECH_INSET_MAX_BUTTONS 3
/** Most lines: two of each row, one of each button, the title, the place, the status, the badge and
 * the release. */
#define MOTECH_INSET_MAX_LINES (2 * MOTECH_INSET_MAX_ROWS + MOTECH_INSET_MAX_BUTTONS + 5)
/** Most flat rectangles of a frame. */
#define MOTECH_INSET_MAX_FILLS 48
/** Most places that a pointer can hit. */
#define MOTECH_INSET_MAX_HITS (MOTECH_INSET_MAX_ROWS + MOTECH_INSET_MAX_BUTTONS)

/**
 * The box at the left of a row.
 * @behavior Names a row with no box, an empty box and a filled one.
 * @invariant MOTECH_INSET_NO_MARK is 0.
 */
typedef enum MoTechInsetMark {
    MOTECH_INSET_NO_MARK = 0,
    MOTECH_INSET_MARK_OFF,
    MOTECH_INSET_MARK_ON
} MoTechInsetMark;

/**
 * One row of the list.
 * @behavior Holds the text at the left, the note at the right, the box and whether the row is grey,
 * as one that nothing can be done with.
 * @invariant Both texts are terminated.
 */
typedef struct MoTechInsetRow {
    char label[MOTECH_EXTRACT_TEXT_CAP];
    char note[MOTECH_EXTRACT_TEXT_CAP];
    MoTechInsetMark mark;
    bool quiet;
} MoTechInsetRow;

/**
 * What the screen shows now.
 * @behavior Holds the title, the place under it, the line over the buttons, the buttons, the number
 * of rows, the call that fills one, how far the bar is and the release version of the game.
 * @invariant No text is null and place and status may be empty. release passes
 * motech_release_valid. row writes the whole row. There are
 * 1 to MOTECH_INSET_MAX_BUTTONS buttons. fraction is 0 to 1, or below 0 for no bar.
 */
typedef struct MoTechInsetView {
    const char *title;
    const char *place;
    const char *status;
    const char *buttons[MOTECH_INSET_MAX_BUTTONS];
    size_t button_count;
    size_t row_count;
    void *self;
    void (*row)(void *self, size_t index, MoTechInsetRow *out);
    float fraction;
    const char *release;
} MoTechInsetView;

/**
 * What a place of the screen is.
 * @behavior Names nothing, a row of the list and a button.
 * @invariant MOTECH_INSET_NOTHING is 0.
 */
typedef enum MoTechInsetPart {
    MOTECH_INSET_NOTHING = 0,
    MOTECH_INSET_ROW,
    MOTECH_INSET_BUTTON
} MoTechInsetPart;

/**
 * A row or a button.
 * @behavior Holds the part and the index in the whole list or among the buttons.
 * @invariant The index of MOTECH_INSET_NOTHING is 0.
 */
typedef struct MoTechInsetTarget {
    MoTechInsetPart part;
    size_t index;
} MoTechInsetTarget;

/**
 * Where a player is on the screen.
 * @behavior Holds what has the focus and the first row in sight.
 * @invariant A zeroed value starts at the first row. Only the calls of this header change it.
 */
typedef struct MoTechInset {
    MoTechInsetTarget focus;
    size_t first;
} MoTechInset;

/**
 * What a key or a button of a pad means here.
 * @behavior Names the four directions, a page of rows either way, accept and back.
 * @invariant A host maps the arrow keys, the pad and the left stick to the same values. Accept and
 * back are for the owner of the list, and motech_inset_move leaves them alone.
 */
typedef enum MoTechInsetInput {
    MOTECH_INSET_UP = 0,
    MOTECH_INSET_DOWN,
    MOTECH_INSET_LEFT,
    MOTECH_INSET_RIGHT,
    MOTECH_INSET_PAGE_UP,
    MOTECH_INSET_PAGE_DOWN,
    MOTECH_INSET_ACCEPT,
    MOTECH_INSET_BACK
} MoTechInsetInput;

/**
 * A flat rectangle.
 * @behavior Holds the place on the surface and the color.
 * @invariant The color is not premultiplied. Only the first fill of a frame lets the game through.
 */
typedef struct MoTechInsetFill {
    MoTechRect rect;
    MoTechExtractColor color;
} MoTechInsetFill;

/**
 * A place that a pointer can hit.
 * @behavior Holds the rectangle on the surface and what it is.
 * @invariant No two places of a frame overlap.
 */
typedef struct MoTechInsetHit {
    MoTechRect rect;
    MoTechInsetTarget target;
} MoTechInsetHit;

/**
 * Everything a host draws for one picture.
 * @behavior Holds the flat rectangles from back to front, then the lines and the wordmark over
 * them. The first rectangle dims the whole picture of the game.
 * @invariant A line is drawn as one of motech/extract_screen.h, at the pen of
 * motech_extract_line_place, in the font MOTECH_EXTRACT_BUILTIN_FONT. Every color is black, white
 * or grey. Everything but the first rectangle lies in the panel.
 */
typedef struct MoTechInsetFrame {
    MoTechRect panel;
    size_t fill_count;
    MoTechInsetFill fills[MOTECH_INSET_MAX_FILLS];
    size_t line_count;
    MoTechExtractLine lines[MOTECH_INSET_MAX_LINES];
    size_t hit_count;
    MoTechInsetHit hits[MOTECH_INSET_MAX_HITS];
    MoTechExtractQuad wordmark[MOTECH_EXTRACT_WORDMARK_PARTS];
} MoTechInsetFrame;

/**
 * Puts the focus on a row or a button.
 * @behavior Moves the focus and scrolls until a focused row is in sight.
 * @invariant Returns MOTECH_ERR_INVALID and changes nothing for a null argument, a view that breaks
 * the rules of its type and a target the view does not have.
 */
[[nodiscard]] int motech_inset_focus(MoTechInset *inset, const MoTechInsetView *view,
                                     MoTechInsetTarget target);

/**
 * Brings the focus back onto the screen after the view changed.
 * @behavior Moves a focus that is past the end to the last row or button, and one on a list that is
 * empty to the first button.
 * @invariant A focus that still fits stays. Returns MOTECH_ERR_INVALID and changes nothing for a
 * null argument and a view that breaks the rules of its type.
 */
[[nodiscard]] int motech_inset_settle(MoTechInset *inset, const MoTechInsetView *view);

/**
 * Moves the focus by one key.
 * @behavior Up and down go through the rows and from the last one to the buttons and back. Left and
 * right go along the buttons. A page goes as many rows as stand in the panel.
 * @invariant The focus stops at each end. Accept and back change nothing. Returns what
 * motech_inset_settle does, and MOTECH_ERR_INVALID for an unknown input.
 */
[[nodiscard]] int motech_inset_move(MoTechInset *inset, const MoTechInsetView *view,
                                    MoTechInsetInput input);

/**
 * Scrolls the list by rows, as a wheel does.
 * @behavior Moves the first row in sight down for a number above 0. A focused row that leaves the
 * panel takes the focus to the nearest one in sight.
 * @invariant The list stops at each end. Returns what motech_inset_settle does.
 */
[[nodiscard]] int motech_inset_scroll(MoTechInset *inset, const MoTechInsetView *view, int rows);

/**
 * Lays out the picture on a surface.
 * @behavior Fills out with what the host draws now. Everything scales evenly and the panel stands
 * in the middle of the surface. Sizes are for a 1280 by 720 surface. A surface taller than wide
 * takes them from 720 by 1280, as motech/extract_screen.h does: the panel is then narrow and high,
 * each note stands under its label and the buttons stand in the middle.
 * @invariant Leaves out unchanged on failure: MOTECH_ERR_INVALID for a null argument, a view that
 * breaks the rules of its type or a width or a height that is not finite and positive.
 */
[[nodiscard]] int motech_inset_frame(const MoTechInset *inset, const MoTechInsetView *view,
                                     float width, float height, MoTechInsetFrame *out);

/**
 * Finds what lies under a pointer.
 * @behavior Returns the row or the button at a point of the surface.
 * @invariant Returns MOTECH_INSET_NOTHING beside every place and for a null frame.
 */
[[nodiscard]] MoTechInsetTarget motech_inset_hit(const MoTechInsetFrame *frame, float x, float y);

#endif
