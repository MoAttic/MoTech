#ifndef MOTECH_VEC3_H
#define MOTECH_VEC3_H

#include <math.h>

/**
 * @module The 3D vector type and its float math, shared by physics and the scene renderer.
 */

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
 * Dot product.
 * @behavior Returns the sum of the component products of a and b.
 * @invariant The result is symmetric in a and b.
 */
static inline float motech_vec3_dot(MoTechVec3 a, MoTechVec3 b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}
/**
 * Cross product.
 * @behavior Returns a cross b, a vector perpendicular to both in a right handed frame.
 * @invariant Swapping the inputs negates the result.
 */
static inline MoTechVec3 motech_vec3_cross(MoTechVec3 a, MoTechVec3 b) {
    return motech_vec3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x);
}
/**
 * Vector length.
 * @behavior Returns the Euclidean length of a.
 * @invariant The result is never negative for a finite input.
 */
static inline float motech_vec3_length(MoTechVec3 a) {
    return sqrtf(motech_vec3_dot(a, a));
}
/**
 * Normalizes a vector.
 * @behavior Returns a divided by its length. A zero or non finite vector gives {0, 0, 0}.
 * @invariant The result is either a unit vector or the zero vector, never a non finite value.
 */
static inline MoTechVec3 motech_vec3_normalize(MoTechVec3 a) {
    float len = motech_vec3_length(a);
    if (!isfinite(len) || !(len > 0.0f)) {
        return motech_vec3(0.0f, 0.0f, 0.0f);
    }
    return motech_vec3_scale(a, 1.0f / len);
}

#endif
