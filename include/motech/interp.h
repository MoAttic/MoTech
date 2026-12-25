#ifndef MOTECH_INTERP_H
#define MOTECH_INTERP_H

#include <stdint.h>

#include "motech/status.h"
#include "motech/vec3.h"

/**
 * @module Generic previous/current interpolation primitives driven only by the engine alpha in 0 to
 * 1. An interpolated pose MUST NOT go back into a simulation.
 */

/**
 * A 2D value, used for screen space progress and offsets.
 * @behavior Holds two float components x and y.
 * @invariant A value is a plain copy with no hidden state.
 */
typedef struct MoTechInterpVec2 {
    float x, y;
} MoTechInterpVec2;

/**
 * A placement of one object: position, yaw in radians and scale.
 * @behavior Holds the position, the yaw around the vertical axis and the per axis scale.
 * @invariant A value is a plain copy with no hidden state.
 */
typedef struct MoTechInterpTransform {
    MoTechVec3 position;
    float yaw; /* radians */
    MoTechVec3 scale;
} MoTechInterpTransform;

/**
 * Tests an alpha.
 * @behavior Returns true when alpha is finite and from 0 to 1 inclusive.
 * @invariant No value is clamped, so a caller sees a bad alpha instead of a silent fix.
 */
bool motech_interp_alpha_valid(double alpha);

/**
 * Interpolates a scalar.
 * @behavior Writes prev at alpha 0, curr at alpha 1 and the blend between them.
 * @invariant Returns MOTECH_ERR_INVALID and leaves out unchanged on a bad alpha, a non finite
 * input or a null out.
 */
int motech_interp_scalar(float prev, float curr, double alpha, float *out);
/**
 * Interpolates a 3D vector.
 * @behavior Blends every component like motech_interp_scalar.
 * @invariant Returns MOTECH_ERR_INVALID and leaves out unchanged on a bad alpha, a non finite
 * input or a null out.
 */
int motech_interp_vec3(MoTechVec3 prev, MoTechVec3 curr, double alpha, MoTechVec3 *out);
/**
 * Interpolates a 2D value.
 * @behavior Blends x and y like motech_interp_scalar.
 * @invariant Returns MOTECH_ERR_INVALID and leaves out unchanged on a bad alpha, a non finite
 * input or a null out.
 */
int motech_interp_vec2(MoTechInterpVec2 prev, MoTechInterpVec2 curr, double alpha,
                       MoTechInterpVec2 *out);
/**
 * Wraps an angle.
 * @behavior Writes the angle in radians wrapped into the range from minus pi up to pi.
 * @invariant Returns MOTECH_ERR_INVALID and leaves out unchanged on a non finite angle or a null
 * out.
 */
int motech_interp_wrap_angle(float radians, float *out);
/**
 * Interpolates an angle along the shortest arc, so a turn across the wrap point never spins the
 * long way round.
 * @behavior Writes the blended angle in radians, wrapped into the range from minus pi up to pi.
 * @invariant Returns MOTECH_ERR_INVALID and leaves out unchanged on a bad alpha, a non finite
 * input or a null out.
 */
int motech_interp_angle(float prev, float curr, double alpha, float *out);
/**
 * Interpolates a rotation along the short way, so a limb never spins the long way round.
 * @behavior Writes the normalized blend of two unit rotations. At the turn of one tick it differs
 * from an even turn by less than a pixel can show. Two rotations exactly half a turn apart are
 * accepted: both ways are equally short and the sign of their dot product picks one.
 * @invariant Returns MOTECH_ERR_INVALID and leaves out unchanged on a bad alpha, a null out or an
 * input without unit length, meaning a squared length more than 0.001 away from 1.
 */
int motech_interp_quat(MoTechQuat prev, MoTechQuat curr, double alpha, MoTechQuat *out);
/**
 * Interpolates the pose of a body between its last two ticks. A body that appears or teleports
 * passes its new pose twice, so it never slides across the world.
 * @behavior Blends the position in a straight line and the rotation like motech_interp_quat.
 * @invariant Returns MOTECH_ERR_INVALID and leaves out unchanged on a refused part or a null
 * argument. The result is for the picture only and never goes back into a simulation.
 */
int motech_interp_pose(const MoTechPose *prev, const MoTechPose *curr, double alpha,
                       MoTechPose *out);
/**
 * Interpolates a transform.
 * @behavior Blends position and scale linearly and the yaw along the shortest arc. The yaw is
 * written wrapped like motech_interp_angle.
 * @invariant Returns MOTECH_ERR_INVALID and leaves out unchanged on a bad alpha, a non finite
 * input or a null argument.
 */
int motech_interp_transform(const MoTechInterpTransform *prev, const MoTechInterpTransform *curr,
                            double alpha, MoTechInterpTransform *out);
/**
 * Progress of a value between two bounds as a fraction from 0 to 1.
 * @behavior Writes how far value lies from start toward end, so a bar or a timeline can use it.
 * @invariant Returns MOTECH_ERR_INVALID and leaves out unchanged when start equals end, an input
 * is non finite, the value lies outside the bounds or out is null. The result is never clamped.
 */
int motech_interp_progress(float start, float end, float value, float *out);
/**
 * Progress of a 2D value between two corners, per axis.
 * @behavior Writes the fraction of each axis like motech_interp_progress.
 * @invariant Returns MOTECH_ERR_INVALID and leaves out unchanged when either axis is refused or
 * out is null.
 */
int motech_interp_progress2(MoTechInterpVec2 start, MoTechInterpVec2 end, MoTechInterpVec2 value,
                            MoTechInterpVec2 *out);

/**
 * The timing of one picture: the seconds since the last picture and the alpha inside the step.
 * @behavior Holds dt in seconds and alpha from 0 to 1.
 * @invariant A value is a plain copy with no hidden state.
 */
typedef struct MoTechInterpPictureWindow {
    double dt;
    double alpha;
} MoTechInterpPictureWindow;

/**
 * Counts the authored frames that are due at a tick count.
 * @behavior Writes how many authored frames at authored_hz have come due after ticks steps of
 * fixed_hz, beyond the last_frame the caller already showed. The caller stores the total
 * (last_frame plus the written count) as its next last_frame, so no state lives here. A fixed rate
 * above the authored rate yields 0 or 1 per tick and a lower one yields several.
 * @invariant Returns MOTECH_ERR_INVALID and leaves out unchanged on a null out, a rate that is not
 * finite or not above 0, a tick count above 2 to the 53rd power, a total of frames due that
 * reaches that power, or a last_frame ahead of the frames due so far.
 */
int motech_interp_cadence_due(double fixed_hz, double authored_hz, uint64_t ticks,
                              uint64_t last_frame, uint64_t *out);
/**
 * Derives the dt and the alpha of one picture from two clock readings and the step accumulator.
 * @behavior Writes dt as now minus previous, both in seconds, and alpha as accumulator divided by
 * fixed_dt.
 * @invariant Returns MOTECH_ERR_INVALID and leaves out unchanged on a null out, a non finite
 * input, a dt past the double range, a clock that went backwards, a fixed_dt not above 0 or an
 * accumulator that gives an alpha outside 0 to 1.
 */
int motech_interp_picture_window(double previous_seconds, double now_seconds, double accumulator,
                                 double fixed_dt, MoTechInterpPictureWindow *out);

#endif
