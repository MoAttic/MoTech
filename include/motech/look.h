#ifndef MOTECH_LOOK_H
#define MOTECH_LOOK_H

#include <stdbool.h>

#include "motech/status.h"

/**
 * @module Late latched mouse look and the relative capture decision, with no device, window or
 * renderer facts in it. Nothing here locks, so a caller with several threads MUST guard the latch.
 */

/**
 * How raw mouse counts become angles.
 * @behavior Holds the yaw and pitch radians per count and a flag that flips the pitch sign.
 * @invariant There is no acceleration, smoothing or dead zone field: every count turns the view by
 * the same angle. Both scales must be finite.
 */
typedef struct MoTechLookTune {
    double yaw_per_count;
    double pitch_per_count;
    bool invert_pitch;
} MoTechLookTune;

/**
 * An angle offset in radians.
 * @behavior Holds a yaw and a pitch offset.
 * @invariant A value is a plain copy with no hidden state.
 */
typedef struct MoTechLookOffset {
    double yaw;
    double pitch;
} MoTechLookOffset;

/**
 * The mouse since the last game tick read it.
 * @behavior Holds the pending offset that no picture has shown and the shown offset that pictures
 * have. It also holds the carry the last picture showed above the pose of the tick, and the alpha
 * of the latest picture.
 * @invariant A zeroed value is a valid empty latch. The last alpha is 1 from a tick to the next
 * picture. The caller owns the threading and nothing here locks.
 */
typedef struct MoTechLook {
    MoTechLookOffset pending;
    MoTechLookOffset shown;
    MoTechLookOffset carry;
    double last_alpha;
} MoTechLook;

/**
 * The facts that decide whether the mouse is captured.
 * @behavior Holds whether a mouse exists, whether the window has focus, and whether a menu, the
 * console, a pause or touch mode is up.
 * @invariant A value is a plain copy with no hidden state.
 */
typedef struct MoTechCaptureInput {
    bool has_mouse;
    bool focused;
    bool menu_open;
    bool console_open;
    bool paused;
    bool touch_mode;
} MoTechCaptureInput;

/**
 * The result of a capture decision.
 * @behavior Says whether to capture the mouse in relative mode and whether to show the system
 * cursor.
 * @invariant The two flags are never both true.
 */
typedef struct MoTechCaptureDecision {
    bool capture_relative;
    bool show_system_cursor;
} MoTechCaptureDecision;

/**
 * Adds raw mouse counts.
 * @behavior Scales the counts by the tune (the pitch sign flips when invert_pitch is set) and adds
 * the angles to the pending offset.
 * @invariant Returns MOTECH_ERR_INVALID and leaves the latch unchanged for a null argument, a tune
 * that is not finite, counts that are not finite, or a turn that would take the offsets of the
 * latch past the range of a double.
 */
int motech_look_add(MoTechLook *look, const MoTechLookTune *tune, double dx, double dy);

/**
 * Takes what the mouse moved and no picture has shown.
 * @behavior Writes the pending offset to out, moves it to the shown offset and clears pending.
 * Returns true when the offset is not zero.
 * @invariant Returns false and writes a zero offset when nothing moved or an argument is null. The
 * carry and the last alpha are not changed.
 */
bool motech_look_take(MoTechLook *look, MoTechLookOffset *out);

/**
 * One render picture at alpha, 0 at a tick and 1 at the next.
 * @behavior Takes the pending counts, then writes everything the mouse moved since the last tick
 * plus the carry that falls away as alpha rises. An alpha that is not finite or above 1 counts as
 * 1 and below 0 counts as 0.
 * @invariant Returns MOTECH_ERR_INVALID and writes nothing for a null argument. The newest count
 * is in every picture and the offset has no jump at a tick.
 */
int motech_look_picture(MoTechLook *look, double alpha, MoTechLookOffset *out);

/**
 * The game tick read the mouse.
 * @behavior Keeps the offset the last picture showed as the carry for the pictures after the tick
 * and clears pending and shown.
 * @invariant The camera does not move at the tick. A tick with no picture since the last one keeps
 * only what was taken since, never the older carry. A null latch is ignored.
 */
void motech_look_tick(MoTechLook *look);

/**
 * Decides the mouse capture.
 * @behavior Captures relative only when a mouse exists and the window has focus and no menu,
 * console, pause or touch mode is up. The system cursor shows when a mouse exists and the capture
 * is off.
 * @invariant Pure: the same input gives the same decision and a null input captures nothing and
 * shows no cursor.
 */
MoTechCaptureDecision motech_look_capture_decide(const MoTechCaptureInput *in);

#endif
