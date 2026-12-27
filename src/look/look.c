#include "motech/look.h"

#include <float.h>
#include <math.h>
#include <stddef.h>

/** One full turn in radians. */
static constexpr double FULL_TURN = 6.283185307179586476925286766559;

/** Cells of one column of a rotation. */
static constexpr size_t SIDE = 3;

/**
 * True for a double that is neither infinite nor a NaN.
 * The isfinite macro of MinGW-w64 also names a float branch for a double, which narrows it.
 */
static bool finite_double(double value) {
    return fabs(value) <= DBL_MAX;
}

/** True when every value of the tune is finite and the pitch limits are in order. */
static bool tune_valid(const MoTechLookTune *tune) {
    bool counts = finite_double(tune->yaw_per_count) && finite_double(tune->pitch_per_count);
    bool rates = finite_double(tune->yaw_per_second) && finite_double(tune->pitch_per_second);
    bool limits = finite_double(tune->pitch_min) && finite_double(tune->pitch_max);
    bool scales = counts && rates;
    return scales && limits && tune->pitch_min <= tune->pitch_max;
}

/** Holds a pitch inside the limits of the tune. */
static double limited(const MoTechLookTune *tune, double pitch) {
    return fmax(tune->pitch_min, fmin(pitch, tune->pitch_max));
}

/** The sign of the pitch of the mouse and the stick. */
static double pitch_sign(const MoTechLookTune *tune) {
    return tune->invert_pitch ? -1.0 : 1.0;
}

int motech_look_turn(MoTechLook *look, const MoTechLookTune *tune, MoTechLookAngles angles) {
    if (!look || !tune || !tune_valid(tune)) {
        return MOTECH_ERR_INVALID;
    }
    const double turned = look->turned + angles.yaw;
    const double pitch = look->pitch + angles.pitch;
    if (!finite_double(turned) || !finite_double(pitch)) {
        return MOTECH_ERR_INVALID;
    }
    look->yaw = remainder(look->yaw + remainder(angles.yaw, FULL_TURN), FULL_TURN);
    look->turned = turned;
    look->pitch = limited(tune, pitch);
    return MOTECH_OK;
}

int motech_look_mouse(MoTechLook *look, const MoTechLookTune *tune, double dx, double dy) {
    if (!tune) {
        return MOTECH_ERR_INVALID;
    }
    const MoTechLookAngles angles = {dx * tune->yaw_per_count,
                                     dy * tune->pitch_per_count * pitch_sign(tune)};
    return motech_look_turn(look, tune, angles);
}

/** True for a stick deflection from -1 to 1. */
static bool deflection(double value) {
    return fabs(value) <= 1.0;
}

int motech_look_stick(MoTechLook *look, const MoTechLookTune *tune, double x, double y,
                      double seconds) {
    bool held = deflection(x) && deflection(y);
    bool timed = finite_double(seconds) && seconds >= 0.0;
    if (!tune || !held || !timed) {
        return MOTECH_ERR_INVALID;
    }
    const MoTechLookAngles angles = {x * tune->yaw_per_second * seconds,
                                     y * tune->pitch_per_second * seconds * pitch_sign(tune)};
    return motech_look_turn(look, tune, angles);
}

int motech_look_reset(MoTechLook *look, const MoTechLookTune *tune, MoTechLookAngles angles) {
    bool finite = finite_double(angles.yaw) && finite_double(angles.pitch);
    if (!look || !tune || !finite) {
        return MOTECH_ERR_INVALID;
    }
    if (!tune_valid(tune)) {
        return MOTECH_ERR_INVALID;
    }
    *look = (MoTechLook){.yaw = remainder(angles.yaw, FULL_TURN),
                         .pitch = limited(tune, angles.pitch),
                         .generation = look->generation + 1U};
    return MOTECH_OK;
}

int motech_look_consume(const MoTechLook *now, MoTechLook *last_tick, MoTechLookAngles *moved) {
    if (!now || !last_tick || !moved) {
        return MOTECH_ERR_INVALID;
    }
    *moved = (MoTechLookAngles){0};
    if (now->generation == last_tick->generation) {
        *moved = (MoTechLookAngles){now->turned - last_tick->turned, now->pitch - last_tick->pitch};
    }
    *last_tick = *now;
    return MOTECH_OK;
}

/** True when both view angles are finite. */
static bool view_finite(const MoTechLook *look) {
    return finite_double(look->yaw) && finite_double(look->pitch);
}

int motech_look_basis(const MoTechLook *look, MoTechLookBasis *out) {
    if (!look || !out || !view_finite(look)) {
        return MOTECH_ERR_INVALID;
    }
    const float sy = (float)sin(look->yaw);
    const float cy = (float)cos(look->yaw);
    const float sp = (float)sin(look->pitch);
    const float cp = (float)cos(look->pitch);
    out->right = motech_vec3(cy, 0.0f, -sy);
    out->up = motech_vec3(sy * sp, cp, cy * sp);
    out->forward = motech_vec3(-sy * cp, sp, -cy * cp);
    return MOTECH_OK;
}

int motech_look_rotation(const MoTechLook *from, const MoTechLook *to, MoTechLookRotation *out) {
    MoTechLookBasis a;
    MoTechLookBasis b;
    if (!out || motech_look_basis(from, &a) != MOTECH_OK) {
        return MOTECH_ERR_INVALID;
    }
    if (motech_look_basis(to, &b) != MOTECH_OK) {
        return MOTECH_ERR_INVALID;
    }
    /* the columns of a camera to world matrix are right, up and back */
    const MoTechVec3 was[] = {a.right, a.up, motech_vec3_scale(a.forward, -1.0f)};
    const MoTechVec3 now[] = {b.right, b.up, motech_vec3_scale(b.forward, -1.0f)};
    for (size_t col = 0; col < SIDE; col++) {
        for (size_t row = 0; row < SIDE; row++) {
            out->m[col * SIDE + row] = motech_vec3_dot(now[row], was[col]);
        }
    }
    return MOTECH_OK;
}

MoTechCaptureDecision motech_look_capture_decide(const MoTechCaptureInput *in) {
    MoTechCaptureDecision decision = {0};
    if (!in) {
        return decision;
    }
    bool playing = !in->menu_open && !in->console_open && !in->paused;
    bool looking = playing && !in->touch_mode;
    decision.capture_relative = in->has_mouse && in->focused && looking;
    decision.show_system_cursor = in->has_mouse && !decision.capture_relative;
    return decision;
}
