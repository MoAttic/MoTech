#include "motech/interp.h"

#include <float.h>
#include <math.h>

constexpr double PI = 3.14159265358979323846;
constexpr double TAU = 2.0 * PI;
constexpr float UNIT_TOLERANCE = 1.0e-3f;

/* The largest count a double holds exactly: 2 to the 53rd power. */
constexpr uint64_t MAX_EXACT_COUNT = 1ULL << 53;

/* The longest turn. A double still steps by less than a millionth of a radian there. */
constexpr double MAX_SPIN_RADIANS = 0x1p32;

/** Tells whether all three members of a vector are finite. */
static bool finite3(MoTechVec3 v) {
    return isfinite(v.x) && isfinite(v.y) && isfinite(v.z);
}

/** Mixes two values by alpha, computed in double. */
static float blend(float prev, float curr, double alpha) {
    return (float)((double)prev * (1.0 - alpha) + (double)curr * alpha);
}

/** Brings an angle into the range from minus pi up to, not including, pi. */
static float wrap(double radians) {
    double r = fmod(radians + PI, TAU);
    if (r < 0.0) {
        r += TAU;
    }
    float out = (float)(r - PI);
    return out >= (float)PI ? -(float)PI : out;
}

/**
 * True for a double that is neither infinite nor a NaN.
 * The isfinite macro of MinGW-w64 also names a float branch for a double, which narrows it.
 */
static bool finite_double(double value) {
    return fabs(value) <= DBL_MAX;
}

bool motech_interp_alpha_valid(double alpha) {
    return finite_double(alpha) && alpha >= 0.0 && alpha <= 1.0;
}

int motech_interp_scalar(float prev, float curr, double alpha, float *out) {
    bool finite = isfinite(prev) && isfinite(curr);
    if (!out || !motech_interp_alpha_valid(alpha) || !finite) {
        return MOTECH_ERR_INVALID;
    }
    *out = blend(prev, curr, alpha);
    return MOTECH_OK;
}

int motech_interp_vec3(MoTechVec3 prev, MoTechVec3 curr, double alpha, MoTechVec3 *out) {
    bool finite = finite3(prev) && finite3(curr);
    if (!out || !motech_interp_alpha_valid(alpha) || !finite) {
        return MOTECH_ERR_INVALID;
    }
    *out = motech_vec3(blend(prev.x, curr.x, alpha), blend(prev.y, curr.y, alpha),
                       blend(prev.z, curr.z, alpha));
    return MOTECH_OK;
}

int motech_interp_vec2(MoTechInterpVec2 prev, MoTechInterpVec2 curr, double alpha,
                       MoTechInterpVec2 *out) {
    bool from = isfinite(prev.x) && isfinite(prev.y);
    bool to = isfinite(curr.x) && isfinite(curr.y);
    bool finite = from && to;
    if (!out || !motech_interp_alpha_valid(alpha) || !finite) {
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
    bool finite = isfinite(prev) && isfinite(curr);
    if (!out || !motech_interp_alpha_valid(alpha) || !finite) {
        return MOTECH_ERR_INVALID;
    }
    /* Each end wraps alone first, so a huge angle cannot swallow the other in the difference. */
    const double from = (double)wrap((double)prev);
    double delta = (double)wrap((double)wrap((double)curr) - from);
    *out = wrap(from + delta * alpha);
    return MOTECH_OK;
}

/** True for a quaternion of length 1. */
static bool unit4(MoTechQuat q) {
    return fabsf(motech_quat_dot(q, q) - 1.0f) <= UNIT_TOLERANCE;
}

int motech_interp_quat(MoTechQuat prev, MoTechQuat curr, double alpha, MoTechQuat *out) {
    bool normalized = unit4(prev) && unit4(curr);
    if (!out || !motech_interp_alpha_valid(alpha) || !normalized) {
        return MOTECH_ERR_INVALID;
    }
    float side = motech_quat_dot(prev, curr) < 0.0f ? -1.0f : 1.0f;
    MoTechQuat mixed =
        motech_quat(blend(prev.x, side * curr.x, alpha), blend(prev.y, side * curr.y, alpha),
                    blend(prev.z, side * curr.z, alpha), blend(prev.w, side * curr.w, alpha));
    MoTechQuat unit = motech_quat_normalize(mixed);
    if (!unit4(unit)) {
        return MOTECH_ERR_INVALID;
    }
    *out = unit;
    return MOTECH_OK;
}

int motech_interp_pose(const MoTechPose *prev, const MoTechPose *curr, double alpha,
                       MoTechPose *out) {
    if (!prev || !curr || !out) {
        return MOTECH_ERR_INVALID;
    }
    MoTechPose pose;
    if (motech_interp_vec3(prev->position, curr->position, alpha, &pose.position) != MOTECH_OK ||
        motech_interp_quat(prev->rotation, curr->rotation, alpha, &pose.rotation) != MOTECH_OK) {
        return MOTECH_ERR_INVALID;
    }
    *out = pose;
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
    bool finite = isfinite(start) && isfinite(end) && isfinite(value);
    if (!out || !finite || start == end) {
        return MOTECH_ERR_INVALID;
    }
    /* Compared as given: beside a far larger bound, the quotient rounds to 1 past the other. */
    if (value < fminf(start, end) || value > fmaxf(start, end)) {
        return MOTECH_ERR_INVALID;
    }
    double p = ((double)value - (double)start) / ((double)end - (double)start);
    *out = (float)p;
    return MOTECH_OK;
}

/** True when a rate is finite and above 0. */
static bool rate_ok(double hz) {
    return finite_double(hz) && hz > 0.0;
}

int motech_interp_cadence_due(double fixed_hz, double authored_hz, uint64_t ticks,
                              uint64_t last_frame, uint64_t *out) {
    bool rated = rate_ok(fixed_hz) && rate_ok(authored_hz);
    if (!out || !rated || ticks > MAX_EXACT_COUNT) {
        return MOTECH_ERR_INVALID;
    }
    /* the product is exact for whole rates, and huge rates divide first so it cannot overflow */
    double product = (double)ticks * authored_hz;
    double total = floor(finite_double(product) ? product / fixed_hz
                                                : (double)ticks * (authored_hz / fixed_hz));
    if (!(total < (double)MAX_EXACT_COUNT) || (double)last_frame > total) {
        return MOTECH_ERR_INVALID;
    }
    *out = (uint64_t)total - last_frame;
    return MOTECH_OK;
}

int motech_interp_picture_window(double previous_seconds, double now_seconds, double accumulator,
                                 double fixed_dt, MoTechInterpPictureWindow *out) {
    bool finite =
        finite_double(previous_seconds) && finite_double(now_seconds) && finite_double(accumulator);
    if (!out || !finite) {
        return MOTECH_ERR_INVALID;
    }
    if (!rate_ok(fixed_dt) || now_seconds < previous_seconds) {
        return MOTECH_ERR_INVALID;
    }
    double alpha = accumulator / fixed_dt;
    double dt = now_seconds - previous_seconds;
    if (!motech_interp_alpha_valid(alpha) || !finite_double(dt)) {
        return MOTECH_ERR_INVALID;
    }
    *out = (MoTechInterpPictureWindow){dt, alpha};
    return MOTECH_OK;
}

int motech_interp_tick_seconds(uint64_t tick, double alpha, double fixed_dt, double *out) {
    bool timed = motech_interp_alpha_valid(alpha) && rate_ok(fixed_dt);
    if (!out || !timed || tick > MAX_EXACT_COUNT) {
        return MOTECH_ERR_INVALID;
    }
    double seconds = ((double)tick + alpha) * fixed_dt;
    if (!finite_double(seconds)) {
        return MOTECH_ERR_INVALID;
    }
    *out = seconds;
    return MOTECH_OK;
}

int motech_interp_spin(const MoTechInterpSpin *spin, double elapsed_seconds,
                       MoTechInterpSpinPose *out) {
    if (!spin || !out) {
        return MOTECH_ERR_INVALID;
    }
    if (fabsf(motech_vec3_length(spin->axis) - 1.0f) > UNIT_TOLERANCE || !finite3(spin->axis)) {
        return MOTECH_ERR_INVALID;
    }
    double turned = spin->start_radians + spin->radians_per_second * elapsed_seconds;
    if (!(fabs(turned) <= MAX_SPIN_RADIANS)) { /* also for a value that is not a number */
        return MOTECH_ERR_INVALID;
    }
    float angle = wrap(turned);
    double half = (double)angle * 0.5;
    float along = (float)sin(half);
    *out = (MoTechInterpSpinPose){
        .angle = angle,
        .rotation = motech_quat_normalize(motech_quat(spin->axis.x * along, spin->axis.y * along,
                                                      spin->axis.z * along, (float)cos(half)))};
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
