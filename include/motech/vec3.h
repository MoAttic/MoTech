#ifndef MOTECH_VEC3_H
#define MOTECH_VEC3_H

#include <math.h>
#include <stddef.h>

/**
 * @module The 3D vector type and its float math, shared by physics and the scene renderer. The
 * rotation of a pose MUST have unit length.
 */

/* The floats of a vector of three, of a vector of four and of a 4x4 matrix. */
constexpr size_t MOTECH_VEC3_FLOATS = 3;
constexpr size_t MOTECH_VEC4_FLOATS = 4;
#define MOTECH_MATRIX_FLOATS 16

/**
 * The one 3D vector of MoTech, shared by physics and the scene renderer.
 * @behavior Holds three float components x, y and z.
 * @invariant A vector is a plain value with no hidden state, so a copy is independent.
 */
typedef struct MoTechVec3 {
    float x, y, z;
} MoTechVec3;

/**
 * Builds a vector.
 * @behavior Returns the vector with the given components.
 * @invariant The components are stored unchanged.
 */
static inline MoTechVec3 motech_vec3(float x, float y, float z) {
    MoTechVec3 v = {x, y, z};
    return v;
}
/**
 * Adds two vectors.
 * @behavior Returns a plus b, component by component.
 * @invariant The inputs are not modified.
 */
static inline MoTechVec3 motech_vec3_add(MoTechVec3 a, MoTechVec3 b) {
    return motech_vec3(a.x + b.x, a.y + b.y, a.z + b.z);
}
/**
 * Subtracts two vectors.
 * @behavior Returns a minus b, component by component.
 * @invariant The inputs are not modified.
 */
static inline MoTechVec3 motech_vec3_sub(MoTechVec3 a, MoTechVec3 b) {
    return motech_vec3(a.x - b.x, a.y - b.y, a.z - b.z);
}
/**
 * Scales a vector.
 * @behavior Returns a with every component multiplied by s.
 * @invariant The input is not modified.
 */
static inline MoTechVec3 motech_vec3_scale(MoTechVec3 a, float s) {
    return motech_vec3(a.x * s, a.y * s, a.z * s);
}
/**
 * Takes the lower of two vectors on each axis.
 * @behavior Returns the least x, y and z. A component that is not a number loses to the other one.
 * @invariant No component is greater than that of a or of b.
 */
static inline MoTechVec3 motech_vec3_min(MoTechVec3 a, MoTechVec3 b) {
    return motech_vec3(fminf(a.x, b.x), fminf(a.y, b.y), fminf(a.z, b.z));
}

/**
 * Takes the higher of two vectors on each axis.
 * @behavior Returns the greatest x, y and z. A component that is not a number loses to the other
 * one.
 * @invariant No component is less than that of a or of b.
 */
static inline MoTechVec3 motech_vec3_max(MoTechVec3 a, MoTechVec3 b) {
    return motech_vec3(fmaxf(a.x, b.x), fmaxf(a.y, b.y), fmaxf(a.z, b.z));
}

/**
 * Multiplies two vectors into their dot product.
 * @behavior Returns the sum of the component products of a and b.
 * @invariant The result is symmetric in a and b.
 */
static inline float motech_vec3_dot(MoTechVec3 a, MoTechVec3 b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}
/**
 * Multiplies two vectors into their cross product.
 * @behavior Returns a cross b, a vector perpendicular to both in a right handed frame.
 * @invariant Swapping the inputs negates the result.
 */
static inline MoTechVec3 motech_vec3_cross(MoTechVec3 a, MoTechVec3 b) {
    return motech_vec3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x);
}
/* Below this a sum of squares may have lost digits to a square that rounded as a subnormal. */
constexpr float MOTECH_VEC3_MIN_SQUARES = 0x1p-100f;

/**
 * The size that brings a tiny vector back into the range of its squares.
 * @behavior Returns the largest magnitude of the three components.
 * @invariant A component that is not a number is passed over, so it stays in the vector.
 */
static inline float motech_vec3_largest(MoTechVec3 a) {
    return fmaxf(fabsf(a.x), fmaxf(fabsf(a.y), fabsf(a.z)));
}
/**
 * Measures the length of a vector.
 * @behavior Returns the Euclidean length of a, also for a vector too small for its squares. A
 * vector whose squared length passes the float range reads as infinity.
 * @invariant The result is never negative for a finite input.
 */
static inline float motech_vec3_length(MoTechVec3 a) {
    float squares = motech_vec3_dot(a, a);
    float largest = squares < MOTECH_VEC3_MIN_SQUARES ? motech_vec3_largest(a) : 0.0f;
    if (largest > 0.0f) {
        MoTechVec3 u = motech_vec3(a.x / largest, a.y / largest, a.z / largest);
        return largest * sqrtf(motech_vec3_dot(u, u));
    }
    return sqrtf(squares);
}
/**
 * Normalizes a vector.
 * @behavior Returns a divided by its length, however small a is. A vector that is zero, not finite
 * or has a squared length past the float range gives {0, 0, 0}.
 * @invariant The result is either a unit vector or the zero vector, never a non finite value.
 */
static inline MoTechVec3 motech_vec3_normalize(MoTechVec3 a) {
    float squares = motech_vec3_dot(a, a);
    float largest = squares < MOTECH_VEC3_MIN_SQUARES ? motech_vec3_largest(a) : 0.0f;
    if (largest > 0.0f) {
        a = motech_vec3(a.x / largest, a.y / largest, a.z / largest);
        squares = motech_vec3_dot(a, a);
    }
    float len = sqrtf(squares);
    if (!isfinite(len) || !(len > 0.0f)) {
        return motech_vec3(0.0f, 0.0f, 0.0f);
    }
    return motech_vec3_scale(a, 1.0f / len);
}

/**
 * A rotation in space.
 * @behavior Holds a unit quaternion with the vector part x, y, z and the real part w.
 * @invariant A quaternion and its negative are the same rotation. {0, 0, 0, 1} turns nothing.
 */
typedef struct MoTechQuat {
    float x, y, z, w;
} MoTechQuat;

/**
 * A place in the world: where a thing is and how it is turned.
 * @behavior Holds a position and a rotation.
 * @invariant The rotation has unit length.
 */
typedef struct MoTechPose {
    MoTechVec3 position;
    MoTechQuat rotation;
} MoTechPose;

/**
 * Builds a quaternion.
 * @behavior Returns the quaternion with the given parts.
 * @invariant The parts are stored unchanged and are not normalized.
 */
static inline MoTechQuat motech_quat(float x, float y, float z, float w) {
    MoTechQuat q = {x, y, z, w};
    return q;
}
/**
 * The rotation that turns nothing.
 * @behavior Returns {0, 0, 0, 1}.
 * @invariant Multiplying by it returns the other rotation.
 */
static inline MoTechQuat motech_quat_identity(void) {
    return motech_quat(0.0f, 0.0f, 0.0f, 1.0f);
}
/**
 * Joins two rotations. a * b turns by b first.
 * @behavior Returns the Hamilton product of a and b.
 * @invariant The product turns by b first, then by a. The inputs are not modified.
 */
static inline MoTechQuat motech_quat_mul(MoTechQuat a, MoTechQuat b) {
    return motech_quat(a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
                       a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
                       a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
                       a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z);
}
/**
 * Reverses a unit rotation.
 * @behavior Returns the rotation that undoes a.
 * @invariant The product of a unit quaternion and its inverse is the identity.
 */
static inline MoTechQuat motech_quat_inverse(MoTechQuat a) {
    return motech_quat(-a.x, -a.y, -a.z, a.w);
}
/**
 * Four part dot product.
 * @behavior Returns the sum of the part products of a and b.
 * @invariant The result is negative when a and b lie on opposite halves of the sphere.
 */
static inline float motech_quat_dot(MoTechQuat a, MoTechQuat b) {
    return a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
}
/**
 * Turns a vector.
 * @behavior Returns v turned by the unit rotation q.
 * @invariant The length of v does not change.
 */
static inline MoTechVec3 motech_quat_rotate(MoTechQuat q, MoTechVec3 v) {
    MoTechVec3 u = motech_vec3(q.x, q.y, q.z);
    MoTechVec3 t = motech_vec3_scale(motech_vec3_cross(u, v), 2.0f);
    return motech_vec3_add(motech_vec3_add(v, motech_vec3_scale(t, q.w)), motech_vec3_cross(u, t));
}
/**
 * Normalizes a quaternion.
 * @behavior Returns a divided by its length, however small a is. A quaternion that is zero, not
 * finite or has a squared length past the float range gives {0, 0, 0, 0}.
 * @invariant The result is either a unit rotation or all zero, never a non finite value.
 */
static inline MoTechQuat motech_quat_normalize(MoTechQuat a) {
    float squares = motech_quat_dot(a, a);
    float largest = fmaxf(motech_vec3_largest(motech_vec3(a.x, a.y, a.z)), fabsf(a.w));
    if (squares < MOTECH_VEC3_MIN_SQUARES && largest > 0.0f) {
        a = motech_quat(a.x / largest, a.y / largest, a.z / largest, a.w / largest);
        squares = motech_quat_dot(a, a);
    }
    float len = sqrtf(squares);
    if (!isfinite(len) || !(len > 0.0f)) {
        return motech_quat(0.0f, 0.0f, 0.0f, 0.0f);
    }
    float s = 1.0f / len;
    return motech_quat(a.x * s, a.y * s, a.z * s, a.w * s);
}

#endif
