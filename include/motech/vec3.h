#ifndef MOTECH_VEC3_H
#define MOTECH_VEC3_H

#include <math.h>

/* The one 3D vector of MoTech, shared by physics and the scene renderer. */
typedef struct MoTechVec3 {
    float x, y, z;
} MoTechVec3;

static inline MoTechVec3 motech_vec3(float x, float y, float z) {
    MoTechVec3 v = {x, y, z};
    return v;
}
static inline MoTechVec3 motech_vec3_add(MoTechVec3 a, MoTechVec3 b) {
    return motech_vec3(a.x + b.x, a.y + b.y, a.z + b.z);
}
static inline MoTechVec3 motech_vec3_sub(MoTechVec3 a, MoTechVec3 b) {
    return motech_vec3(a.x - b.x, a.y - b.y, a.z - b.z);
}
static inline MoTechVec3 motech_vec3_scale(MoTechVec3 a, float s) {
    return motech_vec3(a.x * s, a.y * s, a.z * s);
}
static inline float motech_vec3_dot(MoTechVec3 a, MoTechVec3 b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}
static inline MoTechVec3 motech_vec3_cross(MoTechVec3 a, MoTechVec3 b) {
    return motech_vec3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x);
}
static inline float motech_vec3_length(MoTechVec3 a) {
    return sqrtf(motech_vec3_dot(a, a));
}
/* A zero or non finite vector normalizes to {0, 0, 0}. */
static inline MoTechVec3 motech_vec3_normalize(MoTechVec3 a) {
    float len = motech_vec3_length(a);
    if (!isfinite(len) || !(len > 0.0f)) {
        return motech_vec3(0.0f, 0.0f, 0.0f);
    }
    return motech_vec3_scale(a, 1.0f / len);
}

#endif
