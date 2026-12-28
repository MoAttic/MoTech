#ifndef MOTECH_RENDER_SCENE_MATH_H
#define MOTECH_RENDER_SCENE_MATH_H

#include <float.h>
#include <math.h>

#include "motech/scene.h"
#include "scene_const.h"

/* Private scalar and vector helpers of the scene renderer. No game includes this file. */

/** Holds a value between the low and the high bound. */
static inline float clampf(float v, float lo, float hi) {
    if (v < lo) {
        return lo;
    }
    return v > hi ? hi : v;
}

/** The larger of two values, where b wins over a value that is not a number. */
static inline float maxf(float a, float b) {
    return a > b ? a : b;
}

/** A unit vector square to the unit axis. */
static inline MoTechVec3 side_of(MoTechVec3 axis) {
    bool upright = fabsf(axis.y) > UPRIGHT_COSINE;
    float upward = upright ? 0.0f : 1.0f;
    MoTechVec3 other = {0.0f, upward, 1.0f - upward};
    return motech_vec3_normalize(motech_vec3_cross(other, axis));
}

/** True when every component of the vector is a finite number. */
static inline bool finite3(MoTechVec3 v) {
    return isfinite(v.x) && isfinite(v.y) && isfinite(v.z);
}

/** True when every component of the vector is finite and 0 or more. */
static inline bool nonneg3(MoTechVec3 v) {
    bool signs = v.x >= 0.0f && v.y >= 0.0f && v.z >= 0.0f;
    return finite3(v) && signs;
}

/** True when a surface takes the shadow of a light under the lighting flags of the scene. */
static inline bool takes_shadow(uint32_t lighting, const MoTechMaterial *mat,
                                const MoTechLight *light) {
    bool receives = (mat->flags & MOTECH_SURFACE_RECEIVE_SHADOW) != 0;
    bool casts = (light->flags & MOTECH_LIGHT_NO_SHADOW) == 0;
    return (lighting & MOTECH_LIGHTING_SHADOWS) != 0 && receives && casts;
}

/** Holds radiance in the float range, so that no blend subtracts infinity. A lost one gives 0. */
static inline float held_radiance(float v) {
    return v > 0.0f ? fminf(v, FLT_MAX) : 0.0f;
}

/** Holds every channel of a radiance in the float range. */
static inline MoTechVec3 held_radiance3(MoTechVec3 v) {
    return (MoTechVec3){held_radiance(v.x), held_radiance(v.y), held_radiance(v.z)};
}

#endif
