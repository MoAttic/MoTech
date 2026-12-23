#ifndef MOTECH_INTERP_H
#define MOTECH_INTERP_H

#include "motech/status.h"
#include "motech/vec3.h"

/**
 * @module Generic previous/current interpolation primitives driven only by the engine alpha in 0
 * to 1.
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
 * Interpolates a transform.
 * @behavior Blends position and scale linearly and the yaw along the shortest arc.
 * @invariant Returns MOTECH_ERR_INVALID and leaves out unchanged on a bad alpha, a non finite
 * input or a null out.
 */
int motech_interp_transform(const MoTechInterpTransform *prev, const MoTechInterpTransform *curr,
                            double alpha, MoTechInterpTransform *out);
/**
 * Progress of a value between two bounds as a fraction from 0 to 1.
 * @behavior Writes how far value lies from start toward end, so a bar or a timeline can use it.
 * @invariant Returns MOTECH_ERR_INVALID when start equals end, an input is non finite or the
 * value lies outside the bounds. The result is never clamped.
 */
int motech_interp_progress(float start, float end, float value, float *out);
/**
 * Progress of a 2D value between two corners, per axis.
 * @behavior Writes the fraction of each axis like motech_interp_progress.
 * @invariant Returns MOTECH_ERR_INVALID when either axis is refused, and leaves out unchanged.
 */
int motech_interp_progress2(MoTechInterpVec2 start, MoTechInterpVec2 end, MoTechInterpVec2 value,
                            MoTechInterpVec2 *out);

#endif
