#ifndef MOTECH_UI_H
#define MOTECH_UI_H

#include <stddef.h>
#include <stdint.h>

#include "motech/status.h"

/**
 * @module UI math: 9 slice, safe zone, anchors, refresh rate independent transitions, page enter
 * and exit with a page stack, and motion shapes. A caller MUST advance a transition or a page by
 * elapsed time, never by a frame count, and MUST NOT stretch art to fit a screen shape.
 */

/**
 * A rectangle of floats.
 * @behavior Holds the origin x, y and the size w, h as floats.
 * @invariant The rectangle is a plain value.
 */
typedef struct MoTechRect {
    float x, y, w, h;
} MoTechRect;

/**
 * The widths of a border.
 * @behavior Holds the left, top, right and bottom insets.
 * @invariant The insets are a plain value.
 */
typedef struct MoTechInsets {
    float left, top, right, bottom;
} MoTechInsets;

/* The parts that a nine slice cuts a rectangle into. */
constexpr size_t MOTECH_UI_NINE_SLICE_PARTS = 9;

/**
 * 9 slice. Fills out[9] row by row: top left, top, top right, left, center,
 * right, bottom left, bottom, bottom right. Insets that do not fit shrink
 * together. The same call splits a source texture rect.
 * @behavior Splits the rectangle into nine parts around the insets.
 * @invariant Insets that do not fit shrink together. A side or an inset that is not above 0 counts
 * as 0 and an infinite one as the largest float. No width or height is negative.
 */
void motech_ui_nine_slice(MoTechRect dst, MoTechInsets insets,
                          MoTechRect out[MOTECH_UI_NINE_SLICE_PARTS]);

#define MOTECH_UI_MAX_SAFE_PERCENT 15.0f

/**
 * Safe zone: `percent` (clamped to 0..15) of each dimension is cut from every side.
 * @behavior Returns the rectangle left inside the safe zone.
 * @invariant The percent is clamped to MOTECH_UI_MAX_SAFE_PERCENT and a NaN counts as 0. A side
 * that is not above 0 counts as 0 and an infinite one as the largest float.
 */
MoTechRect motech_ui_safe_rect(float width, float height, float percent);

/**
 * A screen anchor.
 * @behavior Names the corner or the center that an element hangs on.
 * @invariant MOTECH_ANCHOR_TOP_LEFT is 0.
 */
typedef enum MoTechAnchor {
    MOTECH_ANCHOR_TOP_LEFT = 0,
    MOTECH_ANCHOR_TOP_RIGHT,
    MOTECH_ANCHOR_BOTTOM_LEFT,
    MOTECH_ANCHOR_BOTTOM_RIGHT,
    MOTECH_ANCHOR_CENTER
} MoTechAnchor;

/**
 * The layout of one screen.
 * @behavior Holds the screen, the safe rectangle and the center column.
 * @invariant The corners anchor to the safe rectangle and the center is centered in it.
 */
typedef struct MoTechUiLayout {
    MoTechRect screen;
    MoTechRect safe;   /* corners anchor to this */
    MoTechRect center; /* centered in safe, at most max_aspect wide */
} MoTechUiLayout;

/**
 * Computes a layout. max_aspect <= 0 disables the center limit.
 * @behavior Fills the layout for the screen size, the safe percent and the aspect limit.
 * @invariant Ultrawide screens keep the center column narrow.
 */
void motech_ui_layout_compute(MoTechUiLayout *layout, float width, float height, float safe_percent,
                              float max_aspect);

/**
 * The size of one anchored element and how far it stands from its anchor.
 * @behavior Holds the width, the height and the two offsets.
 * @invariant The values are used as they stand.
 */
typedef struct MoTechUiBox {
    float w, h;
    float off_x, off_y;
} MoTechUiBox;

/**
 * Places an element. Offsets move the element inward from its corner. For the center they move
 * right and down.
 * @behavior Returns the rectangle of an element of the box size at the anchor.
 * @invariant The offsets move inward from the corner. An unknown anchor places it at 0, 0.
 */
MoTechRect motech_ui_anchor_rect(const MoTechUiLayout *layout, MoTechAnchor anchor,
                                 MoTechUiBox box);

/**
 * Transition helpers take any delta time. A dt or a rate that is not above 0
 * changes nothing, an infinite dt arrives at the target, and splitting dt in
 * parts gives the same result as one step up to float rounding, so the result
 * does not depend on the refresh rate. A NaN target changes nothing.
 * @behavior Moves current toward target at the rate over dt.
 * @invariant A part of the way that rounds back to current takes one float step toward the target,
 * so a far value keeps moving at a high refresh rate. Split steps match one step up to such
 * rounding.
 */
float motech_ui_approach(float current, float target, float rate, double dt);
/**
 * Smooth approach, see motech_ui_approach for the dt rules.
 * @behavior Moves current toward target at the rate over dt in the smoothed variant.
 * @invariant Rounding is that of motech_ui_approach.
 */
float motech_ui_smooth(float current, float target, float rate, double dt);

/**
 * A timed transition.
 * @behavior Holds the start value, the end value, the duration and the elapsed time.
 * @invariant The value is eased from the elapsed time and the duration. The elapsed time is kept
 * in double, so a transition of many hours neither drifts nor stalls at any refresh rate.
 */
typedef struct MoTechUiTransition {
    float from, to, duration;
    double elapsed;
} MoTechUiTransition;

/**
 * Starts a transition.
 * @behavior Sets the endpoints and the duration and resets the elapsed time.
 * @invariant The elapsed time is 0 afterwards.
 */
void motech_ui_transition_start(MoTechUiTransition *t, float from, float to, float duration);
/**
 * Advances a transition.
 * @behavior Adds dt to the elapsed time, up to the duration.
 * @invariant A dt that is not above 0, or a finished transition, changes nothing.
 */
void motech_ui_transition_advance(MoTechUiTransition *t, double dt);
/**
 * Reads a transition. Eased with smoothstep.
 * @behavior Returns the value between from and to for the elapsed time.
 * @invariant The value equals from at the start and to at the end. A duration that is not above 0
 * is done at once and reads as to.
 */
float motech_ui_transition_value(const MoTechUiTransition *t);
/**
 * Tests a transition.
 * @behavior Returns true when the elapsed time has reached the duration.
 * @invariant The transition is not changed.
 */
bool motech_ui_transition_done(const MoTechUiTransition *t);

/**
 * The phase of a page.
 * @behavior Names where a page is between shut and fully shown.
 * @invariant MOTECH_UI_CLOSED is 0, so a zeroed page is shut.
 */
typedef enum MoTechUiPhase {
    MOTECH_UI_CLOSED = 0,
    MOTECH_UI_ENTER,
    MOTECH_UI_OPEN,
    MOTECH_UI_EXIT
} MoTechUiPhase;

/**
 * A page that enters and exits. It knows nothing of what the page shows.
 * @behavior Holds the phase, the two durations in seconds and the progress from 0 shut to 1 shown.
 * @invariant Only elapsed seconds move the progress. A change of direction keeps it, so the value
 * never jumps.
 */
typedef struct MoTechUiPage {
    MoTechUiPhase phase;
    double enter_seconds, exit_seconds;
    double progress;
} MoTechUiPage;

/**
 * Sets up a shut page. A duration of 0 switches at once.
 * @behavior Stores the durations and shuts the page.
 * @invariant A duration that is negative or not finite is MOTECH_ERR_INVALID and leaves the page
 * unchanged.
 */
[[nodiscard]] int motech_ui_page_init(MoTechUiPage *page, double enter_seconds,
                                      double exit_seconds);
/**
 * Asks a page to show. A page on its way out turns back from where it is.
 * @behavior Moves a shut or exiting page to MOTECH_UI_ENTER.
 * @invariant The progress is kept. A page that is entering or open is unchanged. An enter duration
 * of 0 opens at once.
 */
void motech_ui_page_open(MoTechUiPage *page);
/**
 * Asks a page to leave. A page on its way in turns back from where it is.
 * @behavior Moves an entering or open page to MOTECH_UI_EXIT.
 * @invariant The progress is kept. A page that is exiting or shut is unchanged. An exit duration of
 * 0 shuts at once.
 */
void motech_ui_page_close(MoTechUiPage *page);
/**
 * Advances a page by dt seconds.
 * @behavior Moves the progress and ends the phase at MOTECH_UI_OPEN or MOTECH_UI_CLOSED.
 * @invariant A negative or NaN dt is MOTECH_ERR_INVALID and changes nothing. Split steps reach the
 * same phase as one step at any rate. An infinite dt arrives.
 */
[[nodiscard]] int motech_ui_page_advance(MoTechUiPage *page, double dt);
/**
 * Reads how much of the page is shown, eased with smoothstep.
 * @behavior Returns 0 for shut through 1 for shown.
 * @invariant The same curve serves both directions. A crossfade uses it as the alpha.
 */
float motech_ui_page_value(const MoTechUiPage *page);

#define MOTECH_UI_STACK_MAX 8

/**
 * One page of a stack.
 * @behavior Holds the caller's id of the page and its state.
 * @invariant The id means nothing to the stack beyond equality.
 */
typedef struct MoTechUiStackEntry {
    uint32_t id;
    MoTechUiPage page;
} MoTechUiStackEntry;

/**
 * Nested pages in draw order, the bottom one first.
 * @behavior Holds the pages that are not shut yet and their count.
 * @invariant No entry is MOTECH_UI_CLOSED and no two entries share an id. A zeroed stack is empty.
 */
typedef struct MoTechUiStack {
    MoTechUiStackEntry entries[MOTECH_UI_STACK_MAX];
    size_t count;
} MoTechUiStack;

/**
 * Pushes a page on top. Pushing a page that is still exiting turns it back and raises it to the
 * top.
 * @behavior Opens the page of the id as the top entry.
 * @invariant A live id is MOTECH_ERR_EXISTS, a full stack is MOTECH_ERR_FULL and a bad duration is
 * MOTECH_ERR_INVALID. Each leaves the stack unchanged.
 */
[[nodiscard]] int motech_ui_stack_push(MoTechUiStack *stack, uint32_t id, double enter_seconds,
                                       double exit_seconds);
/**
 * Pops the topmost page that is not already exiting.
 * @behavior Closes that page. It stays in the stack until it is shut.
 * @invariant A stack with no such page is MOTECH_ERR_NOT_FOUND.
 */
[[nodiscard]] int motech_ui_stack_pop(MoTechUiStack *stack);
/**
 * Closes every page.
 * @behavior Sends all entries to MOTECH_UI_EXIT.
 * @invariant Entries with an exit duration of 0 leave at once.
 */
void motech_ui_stack_close(MoTechUiStack *stack);
/**
 * Advances every page by dt seconds and drops the shut ones.
 * @behavior Moves all entries as motech_ui_page_advance does.
 * @invariant A negative or NaN dt is MOTECH_ERR_INVALID and changes nothing. The draw order of the
 * kept entries does not change.
 */
[[nodiscard]] int motech_ui_stack_advance(MoTechUiStack *stack, double dt);
/**
 * Reads how much the pages above an entry cover it. A parent slides or fades by this while a child
 * is pushed or popped.
 * @behavior Returns the largest value of the entries above the index.
 * @invariant The top entry and an index past the end read 0.
 */
float motech_ui_stack_cover(const MoTechUiStack *stack, size_t index);

/*
 * Motion shapes. Each takes a shown amount from 0 to 1, clamps it and reads a NaN as 0. None scales
 * content: draw chrome through motech_ui_nine_slice at the rectangle and clip the rest to it.
 */

/**
 * A screen edge.
 * @behavior Names the side that a page slides in from.
 * @invariant MOTECH_UI_EDGE_LEFT is 0.
 */
typedef enum MoTechUiEdge {
    MOTECH_UI_EDGE_LEFT = 0,
    MOTECH_UI_EDGE_RIGHT,
    MOTECH_UI_EDGE_TOP,
    MOTECH_UI_EDGE_BOTTOM
} MoTechUiEdge;

/**
 * The direction that two doors part.
 * @behavior Names a sideways or an up and down door.
 * @invariant MOTECH_UI_DOORS_SIDEWAYS is 0.
 */
typedef enum MoTechUiDoors { MOTECH_UI_DOORS_SIDEWAYS = 0, MOTECH_UI_DOORS_UPRIGHT } MoTechUiDoors;

/**
 * Slides a rectangle in from an edge of the screen.
 * @behavior Returns the rectangle just past the edge at 0 and at rest at 1.
 * @invariant The size never changes. An unknown edge stays at rest.
 */
MoTechRect motech_ui_slide_rect(MoTechRect rest, MoTechRect screen, MoTechUiEdge edge, float shown);
/**
 * Parts two doors that together cover an area.
 * @behavior Writes the left and right halves, or the top and bottom halves, moved outward by open.
 * @invariant The doors meet at 0 and clear the area at 1. Each keeps half of the area as its size.
 * An unknown direction parts sideways.
 */
void motech_ui_door_rects(MoTechRect area, MoTechUiDoors doors, float open, MoTechRect out[2]);
/**
 * Grows a panel from its center, each axis on its own.
 * @behavior Returns a centered part of the rectangle, across wide and down tall.
 * @invariant 1 and 1 gives the rectangle back.
 */
MoTechRect motech_ui_expand_rect(MoTechRect rest, float across, float down);
/**
 * Cuts one stage out of a page value, to run motions one after another.
 * @behavior Returns 0 up to from, 1 from to on and the straight part between.
 * @invariant The result is in 0 to 1. A stage with no length switches at to.
 */
float motech_ui_stage(float value, float from, float to);

#endif
