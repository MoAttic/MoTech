#ifndef MOTECH_MAT4_H
#define MOTECH_MAT4_H

#include "motech/vec3.h"

/**
 * @module The 4x4 matrix that places a mesh in a scene. Matrices are column major and affine, and
 * the last row of one MUST be 0 0 0 1.
 */

/**
 * Column major 4x4, m[column * 4 + row]. Affine use: the last row is 0 0 0 1.
 * @behavior Holds 16 floats of a 4x4 matrix.
 * @invariant Elements are column major, so m[column * 4 + row].
 */
typedef struct MoTechMat4 {
    float m[MOTECH_MATRIX_FLOATS];
} MoTechMat4;

/**
 * Identity matrix.
 * @behavior Returns the matrix that changes nothing.
 * @invariant Multiplying by it returns the other matrix.
 */
[[nodiscard]] MoTechMat4 motech_mat4_identity(void);
/**
 * Translation matrix.
 * @behavior Returns the matrix that moves a point by the offset.
 * @invariant Directions are not changed by it.
 */
[[nodiscard]] MoTechMat4 motech_mat4_translation(MoTechVec3 offset);
/**
 * Scaling matrix.
 * @behavior Returns the matrix that scales each axis by its factor.
 * @invariant The translation part is 0.
 */
[[nodiscard]] MoTechMat4 motech_mat4_scaling(MoTechVec3 factors);
/**
 * Rotation of `radians` around the Y axis (counter clockwise seen from above).
 * @behavior Returns the rotation matrix around Y.
 * @invariant The angle is in radians.
 */
[[nodiscard]] MoTechMat4 motech_mat4_rotation_y(float radians);
/**
 * Multiplies two matrices. a * b applies b first.
 * @behavior Returns the product of a and b.
 * @invariant The product applies b first, then a.
 */
[[nodiscard]] MoTechMat4 motech_mat4_mul(const MoTechMat4 *a, const MoTechMat4 *b);
/**
 * Transforms a point.
 * @behavior Returns the point moved by the matrix.
 * @invariant The translation of the matrix applies.
 */
[[nodiscard]] MoTechVec3 motech_mat4_point(const MoTechMat4 *m, MoTechVec3 p);
/**
 * Rotates a direction, the translation is ignored. Not normalized.
 * @behavior Returns the direction turned by the matrix.
 * @invariant The translation of the matrix is ignored and the result is not normalized.
 */
[[nodiscard]] MoTechVec3 motech_mat4_direction(const MoTechMat4 *m, MoTechVec3 d);

#endif
