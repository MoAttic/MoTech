#ifndef MOTECH_SUPPORT_TAP_H
#define MOTECH_SUPPORT_TAP_H

#include <stdint.h>

#include "motech/status.h"
#include "motech/support_splash.h"
#include "motech/ui.h"

/**
 * @module Touch taps on the support screen, and on no other screen. A tap is a finger that goes
 * down inside a row and comes up inside the same row. A host opts in by handing the fingers of its
 * support screen to motech_support_tap_step while that screen is up, and MUST NOT hand them to any
 * other menu. The module opens nothing itself: the host opens the address of a link row with its
 * own opener and closes the screen on Continue. A caller MUST check the status of a call before it
 * reads an output.
 */

/**
 * A row of the screen that a tap can press.
 * @behavior Names the support link, the link to the other work of the author and Continue.
 * @invariant MOTECH_SUPPORT_ROW_NONE is 0, so a zeroed value names no row.
 */
typedef enum MoTechSupportRow : uint32_t {
    MOTECH_SUPPORT_ROW_NONE = 0,
    MOTECH_SUPPORT_ROW_LINK,
    MOTECH_SUPPORT_ROW_MORE_WORK,
    MOTECH_SUPPORT_ROW_CONTINUE
} MoTechSupportRow;

/**
 * Where the rows are drawn.
 * @behavior Holds one rectangle for each row, in the units of the touch points.
 * @invariant Every value is finite and no size is negative. A row holds its left and top edge and
 * not its right and bottom edge.
 */
typedef struct MoTechSupportRows {
    MoTechRect link;
    MoTechRect more_work;
    MoTechRect continue_row;
} MoTechSupportRows;

/**
 * What a finger did.
 * @behavior Names the start, the end and the loss of a touch.
 * @invariant MOTECH_SUPPORT_TOUCH_DOWN is 1, so 0 is never a valid phase.
 */
typedef enum MoTechSupportTouchPhase : uint32_t {
    MOTECH_SUPPORT_TOUCH_DOWN = 1,
    MOTECH_SUPPORT_TOUCH_UP,
    MOTECH_SUPPORT_TOUCH_CANCEL
} MoTechSupportTouchPhase;

/**
 * One touch sample.
 * @behavior Holds the id of the finger, what it did and where.
 * @invariant x and y are finite. A cancel reads neither.
 */
typedef struct MoTechSupportTouch {
    uint64_t finger;
    MoTechSupportTouchPhase phase;
    float x, y;
} MoTechSupportTouch;

/**
 * The tap in progress.
 * @behavior Holds the row a finger went down in and that finger.
 * @invariant A zeroed value holds no tap. Fields are private to the module.
 */
typedef struct MoTechSupportTap {
    uint64_t finger;
    MoTechSupportRow pressed;
} MoTechSupportTap;

/**
 * What a touch did to the screen.
 * @behavior Holds the row that was tapped and, for a link row, the address to open.
 * @invariant row is MOTECH_SUPPORT_ROW_NONE when nothing was tapped. url is null unless row is a
 * link row.
 */
typedef struct MoTechSupportTapped {
    MoTechSupportRow row;
    const char *url;
} MoTechSupportTapped;

/**
 * Takes one touch sample on the open support screen.
 * @behavior A finger that goes down in a row starts a tap there. One tap runs at a time, so other
 * fingers do nothing until it ends. The tap presses its row when its finger comes up inside that
 * row. A finger that comes up elsewhere and a cancel end the tap and press nothing. A link row the
 * game has no button for takes no tap. A splash that never opened takes none at all.
 * @invariant Returns MOTECH_ERR_INVALID and leaves tap and out unchanged for a null argument, a
 * phase that is none of MoTechSupportTouchPhase, a point that is not finite or a rectangle that
 * breaks the rules of MoTechSupportRows.
 */
[[nodiscard]] int motech_support_tap_step(MoTechSupportTap *tap, const MoTechSupportSplash *splash,
                                          const MoTechSupportRows *rows,
                                          const MoTechSupportTouch *touch,
                                          MoTechSupportTapped *out);

#endif
