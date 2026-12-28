#ifndef MOTECH_LOOK_H
#define MOTECH_LOOK_H

#include <stdbool.h>
#include <stdint.h>

#include "motech/status.h"
#include "motech/vec3.h"

/**
 * @module Camera look at the rate of the input, and the relative capture decision, with no device,
 * window or renderer facts in it. A look is a plain value and nothing here locks, so one thread
 * owns it and MUST share it with other threads through motech/look_mailbox.h.
 */

/**
 * How mouse counts and stick deflections become angles, and where the pitch ends.
 * @behavior Holds the radians per mouse count, the radians per second of a stick at full
 * deflection, the two pitch limits and a flag that flips the pitch of the mouse and the stick.
 * @invariant There is no acceleration, smoothing or dead zone field. No field has a default.
 * Every value must be finite and pitch_min must be below pitch_max, so limits left at zero are
 * refused.
 */
typedef struct MoTechLookTune {
    double yaw_per_count;
    double pitch_per_count;
    double yaw_per_second;
    double pitch_per_second;
    double pitch_min;
    double pitch_max;
    bool invert_pitch;
} MoTechLookTune;

/**
 * The live view angles, and at the same time one snapshot of them.
 * @behavior Holds the yaw and pitch in radians, the yaw turned since the last reset without any
 * wrap, and the generation that each reset raises. A positive yaw turns counter clockwise seen
 * from above and a positive pitch looks up, in the right handed +Y up world of the scene.
 * @invariant A zeroed value looks along -Z and is valid. The yaw stays inside one half turn of
 * zero. A copy is a complete snapshot with no hidden state.
 */
typedef struct MoTechLook {
    double yaw;
    double pitch;
    double turned;
    uint64_t generation;
} MoTechLook;

/**
 * A pair of view angles in radians, absolute or as a change.
 * @behavior Holds a yaw and a pitch.
 * @invariant A value is a plain copy with no hidden state.
 */
typedef struct MoTechLookAngles {
    double yaw;
    double pitch;
} MoTechLookAngles;

/**
 * The three axes of the camera in the world.
 * @behavior Holds the unit vectors to the right, up and forward of the view.
 * @invariant The three are perpendicular and the right axis is level, so the view never rolls.
 */
typedef struct MoTechLookBasis {
    MoTechVec3 right;
    MoTechVec3 up;
    MoTechVec3 forward;
} MoTechLookBasis;

/* The floats of a 3x3 rotation. */
constexpr size_t MOTECH_LOOK_ROTATION_FLOATS = 9;

/**
 * A rotation inside the space of the camera.
 * @behavior Holds a 3x3 rotation, column major, with x right, y up and z back.
 * @invariant The matrix is orthonormal.
 */
typedef struct MoTechLookRotation {
    float m[MOTECH_LOOK_ROTATION_FLOATS];
} MoTechLookRotation;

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
 * Turns the view by raw mouse counts.
 * @behavior Scales the counts by the tune and turns the view at once. The pitch stops at its
 * limits, so a count past a limit is dropped and the first count back moves the view.
 * @invariant Returns MOTECH_ERR_INVALID and leaves the look unchanged for a null argument, a bad
 * tune or a turn that is not finite.
 */
int motech_look_mouse(MoTechLook *look, const MoTechLookTune *tune, double dx, double dy);

/**
 * Turns the view by a stick held for a time.
 * @behavior Scales the deflections, each from -1 to 1, by the rates of the tune and by the
 * seconds, and turns the view like the mouse does. The caller applies its dead zone first.
 * @invariant Returns MOTECH_ERR_INVALID and leaves the look unchanged for a null argument, a bad
 * tune, a deflection outside -1 to 1 or a time that is negative or not finite.
 */
int motech_look_stick(MoTechLook *look, const MoTechLookTune *tune, double x, double y,
                      double seconds);

/**
 * Turns the view by angles of the game, such as a recoil.
 * @behavior Adds the angles and stops the pitch at its limits. The invert flag does not apply.
 * @invariant Returns MOTECH_ERR_INVALID and leaves the look unchanged for a null argument, a bad
 * tune or an angle that is not finite.
 */
int motech_look_turn(MoTechLook *look, const MoTechLookTune *tune, MoTechLookAngles angles);

/**
 * Sets the view, for a spawn, a teleport or a cutscene.
 * @behavior Writes the angles with the pitch inside its limits, clears the turned yaw and raises
 * the generation by one.
 * @invariant Returns MOTECH_ERR_INVALID and leaves the look unchanged for a null argument, a bad
 * tune or an angle that is not finite. A look that a mailbox shares is reset through the mailbox.
 */
int motech_look_reset(MoTechLook *look, const MoTechLookTune *tune, MoTechLookAngles angles);

/**
 * The game tick reads the view.
 * @behavior Writes to moved what the view turned from the snapshot of the last tick to the look
 * of now, then makes now the snapshot of the last tick. It works at any tick rate.
 * @invariant A reset between the two gives zero movement. Returns MOTECH_ERR_INVALID and writes
 * nothing for a null argument.
 */
int motech_look_consume(const MoTechLook *now, MoTechLook *last_tick, MoTechLookAngles *moved);

/**
 * The axes of a view.
 * @behavior Turns the camera by the yaw around the world up axis and then by the pitch around its
 * own right axis.
 * @invariant Returns MOTECH_ERR_INVALID and writes nothing for a null argument or angles that are
 * not finite.
 */
int motech_look_basis(const MoTechLook *look, MoTechLookBasis *out);

/**
 * The rotation from the view of a tick to the view of now.
 * @behavior Writes the matrix that takes a direction in the camera space of from into the camera
 * space of to. A renderer puts it in front of the view matrix of the tick.
 * @invariant Returns MOTECH_ERR_INVALID and writes nothing for a null argument or angles that are
 * not finite. Two equal views give the identity.
 */
int motech_look_rotation(const MoTechLook *from, const MoTechLook *to, MoTechLookRotation *out);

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
