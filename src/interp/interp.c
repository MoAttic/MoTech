#include "motech/interp.h"

#include <math.h>

constexpr double PI = 3.14159265358979323846;
constexpr double TAU = 2.0 * PI;

static bool finite3(MoTechVec3 v) {
    return isfinite(v.x) && isfinite(v.y) && isfinite(v.z);
}

static float blend(float prev, float curr, double alpha) {
    return (float)((double)prev * (1.0 - alpha) + (double)curr * alpha);
}

static float wrap(double radians) {
    double r = fmod(radians + PI, TAU);
    if (r < 0.0) {
        r += TAU;
    }
    float out = (float)(r - PI);
    return out >= (float)PI ? -(float)PI : out;
}

bool motech_interp_alpha_valid(double alpha) {
    return isfinite(alpha) && alpha >= 0.0 && alpha <= 1.0;
}

int motech_interp_scalar(float prev, float curr, double alpha, float *out) {
    if (!out || !motech_interp_alpha_valid(alpha) || !isfinite(prev) || !isfinite(curr)) {
        return MOTECH_ERR_INVALID;
    }
    *out = blend(prev, curr, alpha);
    return MOTECH_OK;
}

int motech_interp_vec3(MoTechVec3 prev, MoTechVec3 curr, double alpha, MoTechVec3 *out) {
    if (!out || !motech_interp_alpha_valid(alpha) || !finite3(prev) || !finite3(curr)) {
        return MOTECH_ERR_INVALID;
    }
    *out = motech_vec3(blend(prev.x, curr.x, alpha), blend(prev.y, curr.y, alpha),
                       blend(prev.z, curr.z, alpha));
    return MOTECH_OK;
}

int motech_interp_vec2(MoTechInterpVec2 prev, MoTechInterpVec2 curr, double alpha,
                       MoTechInterpVec2 *out) {
    if (!out || !motech_interp_alpha_valid(alpha) || !isfinite(prev.x) || !isfinite(prev.y) ||
        !isfinite(curr.x) || !isfinite(curr.y)) {
        return MOTECH_ERR_INVALID;
    }
    *out = (MoTechInterpVec2){blend(prev.x, curr.x, alpha), blend(prev.y, curr.y, alpha)};
    return MOTECH_OK;
}

int motech_interp_wrap_angle(float radians, float *out) {
    if (!out || !isfinite(radians)) {
        return MOTECH_ERR_INVALID;
    }
    *out = wrap((double)radians);
    return MOTECH_OK;
}

int motech_interp_angle(float prev, float curr, double alpha, float *out) {
    if (!out || !motech_interp_alpha_valid(alpha) || !isfinite(prev) || !isfinite(curr)) {
        return MOTECH_ERR_INVALID;
    }
    double delta = (double)wrap((double)curr - (double)prev);
    *out = wrap((double)prev + delta * alpha);
    return MOTECH_OK;
}

int motech_interp_transform(const MoTechInterpTransform *prev, const MoTechInterpTransform *curr,
                            double alpha, MoTechInterpTransform *out) {
    if (!prev || !curr || !out) {
        return MOTECH_ERR_INVALID;
    }
    MoTechInterpTransform t;
    if (motech_interp_vec3(prev->position, curr->position, alpha, &t.position) != MOTECH_OK ||
        motech_interp_angle(prev->yaw, curr->yaw, alpha, &t.yaw) != MOTECH_OK ||
        motech_interp_vec3(prev->scale, curr->scale, alpha, &t.scale) != MOTECH_OK) {
        return MOTECH_ERR_INVALID;
    }
    *out = t;
    return MOTECH_OK;
}

int motech_interp_progress(float start, float end, float value, float *out) {
    if (!out || !isfinite(start) || !isfinite(end) || !isfinite(value) || start == end) {
        return MOTECH_ERR_INVALID;
    }
    double p = ((double)value - (double)start) / ((double)end - (double)start);
    if (p < 0.0 || p > 1.0) {
        return MOTECH_ERR_INVALID;
    }
    *out = (float)p;
    return MOTECH_OK;
}

int motech_interp_progress2(MoTechInterpVec2 start, MoTechInterpVec2 end, MoTechInterpVec2 value,
                            MoTechInterpVec2 *out) {
    MoTechInterpVec2 p;
    if (!out || motech_interp_progress(start.x, end.x, value.x, &p.x) != MOTECH_OK ||
        motech_interp_progress(start.y, end.y, value.y, &p.y) != MOTECH_OK) {
        return MOTECH_ERR_INVALID;
    }
    *out = p;
    return MOTECH_OK;
}
