#include "motech/interp.h"

#include <math.h>

constexpr double PI = 3.14159265358979323846;
constexpr double TAU = 2.0 * PI;

/* The largest count a double holds exactly: 2 to the 53rd power. */
constexpr uint64_t MAX_EXACT_COUNT = 1ULL << 53;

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

/** True when a rate is finite and above 0. */
static bool rate_ok(double hz) {
    return isfinite(hz) && hz > 0.0;
}

int motech_interp_cadence_due(double fixed_hz, double authored_hz, uint64_t ticks,
                              uint64_t last_frame, uint64_t *out) {
    if (!out || !rate_ok(fixed_hz) || !rate_ok(authored_hz) || ticks > MAX_EXACT_COUNT) {
        return MOTECH_ERR_INVALID;
    }
    double total = floor((double)ticks * authored_hz / fixed_hz);
    if (!(total < (double)MAX_EXACT_COUNT) || (double)last_frame > total) {
        return MOTECH_ERR_INVALID;
    }
    *out = (uint64_t)total - last_frame;
    return MOTECH_OK;
}

int motech_interp_picture_window(double previous_seconds, double now_seconds, double accumulator,
                                 double fixed_dt, MoTechInterpPictureWindow *out) {
    if (!out || !isfinite(previous_seconds) || !isfinite(now_seconds) || !isfinite(accumulator) ||
        !rate_ok(fixed_dt) || now_seconds < previous_seconds) {
        return MOTECH_ERR_INVALID;
    }
    double alpha = accumulator / fixed_dt;
    if (!motech_interp_alpha_valid(alpha)) {
        return MOTECH_ERR_INVALID;
    }
    *out = (MoTechInterpPictureWindow){now_seconds - previous_seconds, alpha};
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
