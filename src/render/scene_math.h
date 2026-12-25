#ifndef MOTECH_RENDER_SCENE_MATH_H
#define MOTECH_RENDER_SCENE_MATH_H

#include <math.h>

#include "motech/scene.h"

/* Private scalar and vector checks of the scene renderer. No game includes this file. */

/** Holds a value between the low and the high bound. */
static inline float clampf(float v, float lo, float hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

/** The larger of two values, where b wins over a value that is not a number. */
static inline float maxf(float a, float b) {
    return a > b ? a : b;
}

/** True when every component of the vector is a finite number. */
static inline bool finite3(MoTechVec3 v) {
    return isfinite(v.x) && isfinite(v.y) && isfinite(v.z);
}

/** True when every component of the vector is finite and 0 or more. */
static inline bool nonneg3(MoTechVec3 v) {
    return finite3(v) && v.x >= 0.0f && v.y >= 0.0f && v.z >= 0.0f;
}

#endif
