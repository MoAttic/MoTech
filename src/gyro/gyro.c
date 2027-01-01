#include "motech/gyro.h"

#include <math.h>
#include <stddef.h>

/** The longest time between two readings that one rate can stand for. */
static constexpr uint64_t GAP_NS = 100000000;

static constexpr double SECONDS_PER_NS = 1e-9;

/** Gravity in meters per second squared. */
static constexpr float GRAVITY = 9.80665f;

/** An accelerometer weaker than this falls freely and shows no direction. */
static constexpr float FREE_FALL = 1.0f;

/** The part of gravity that a shake adds or takes until the accelerometer no longer counts. */
static constexpr float SHAKE_PART = 0.5f;

/** The seconds in which the accelerometer corrects most of an error of the direction up. */
static constexpr float SETTLE_SECONDS = 0.5f;

/**
 * How far the yaw of a player may lean away from the vertical before it counts less, as one over
 * the cosine of 45 degrees. Hands do not turn around the exact vertical.
 */
static constexpr double LEAN = 1.4142135623730951;

/** What lying still is: how long, in how many readings, and how much each sensor may differ. */
static constexpr uint64_t STILL_NS = MOTECH_NS_PER_SECOND;
static constexpr uint32_t STILL_READINGS = 32;
static constexpr float STILL_RATE_SPAN = 0.03f;
static constexpr float STILL_ACCEL_SPAN = 0.4f;

/** No gyro drifts faster, so a faster steady turn is the player. */
static constexpr float DRIFT_MOST = 0.1f;

bool motech_gyro_active(MoTechGyroMode mode, MoTechGyroHold hold) {
    switch (mode) {
    case MOTECH_GYRO_ALWAYS_ON:
        return true;
    case MOTECH_GYRO_WHILE_AIMING:
        return hold.aiming;
    case MOTECH_GYRO_HOLD_TO_ENABLE:
        return hold.button;
    case MOTECH_GYRO_HOLD_TO_PAUSE:
        return !hold.button;
    case MOTECH_GYRO_OFF:
    case MOTECH_GYRO_MODE_COUNT:
    default:
        return false;
    }
}

/** True for a value from low to high. A NaN is outside. */
static bool within(double value, double low, double high) {
    return value >= low && value <= high;
}

/** True when every setting is inside its limits. */
static bool tune_valid(const MoTechGyroTune *tune) {
    bool named = (unsigned)tune->mode < MOTECH_GYRO_MODE_COUNT &&
                 (unsigned)tune->space < MOTECH_GYRO_SPACE_COUNT;
    bool scaled =
        within(tune->sensitivity, MOTECH_GYRO_SENSITIVITY_MIN, MOTECH_GYRO_SENSITIVITY_MAX);
    return named && scaled &&
           within(tune->vertical_ratio, MOTECH_GYRO_VERTICAL_MIN, MOTECH_GYRO_VERTICAL_MAX);
}

/** True for a reading of a sensor with three finite values. */
static bool event_valid(const MoTechSensorEvent *event) {
    bool sensor = event->type == MOTECH_INPUT_GYRO || event->type == MOTECH_INPUT_ACCEL;
    bool finite = isfinite(event->value.x) && isfinite(event->value.y);
    return sensor && finite && isfinite(event->value.z);
}

/** The time since the last reading, or 0 when the stream just began, broke or went back. */
static uint64_t take_interval(uint64_t *last, uint64_t now) {
    const uint64_t since = *last != 0 && now > *last ? now - *last : 0;
    *last = now;
    return since <= GAP_NS ? since : 0;
}

/** Adds a reading to a span and returns the largest difference on one axis. */
static float widen(MoTechGyroSpan *span, MoTechVec3 value, bool first) {
    if (first) {
        *span = (MoTechGyroSpan){value, value};
    }
    span->low = motech_vec3(fminf(span->low.x, value.x), fminf(span->low.y, value.y),
                            fminf(span->low.z, value.z));
    span->high = motech_vec3(fmaxf(span->high.x, value.x), fmaxf(span->high.y, value.y),
                             fmaxf(span->high.z, value.z));
    return motech_vec3_largest(motech_vec3_sub(span->high, span->low));
}

/** Ends the quiet stretch. The next reading of the gyro starts another. */
static void stir(MoTechGyro *gyro) {
    gyro->still_readings = 0;
    gyro->still_accels = 0;
}

/** Watches the gyro for a quiet stretch and takes its mean as the drift. */
static void watch_rate(MoTechGyro *gyro, MoTechVec3 rate, uint64_t now) {
    const bool first = gyro->still_readings == 0;
    const float span = widen(&gyro->still_rate, rate, first);
    if (span > STILL_RATE_SPAN || motech_vec3_largest(rate) > DRIFT_MOST) {
        stir(gyro);
        return;
    }
    if (first) {
        gyro->still_ns = now;
        gyro->still_mean = rate;
    }
    gyro->still_readings++;
    const MoTechVec3 off = motech_vec3_sub(rate, gyro->still_mean);
    gyro->still_mean = motech_vec3_add(gyro->still_mean,
                                       motech_vec3_scale(off, 1.0f / (float)gyro->still_readings));
    if (now - gyro->still_ns >= STILL_NS && gyro->still_readings >= STILL_READINGS) {
        gyro->drift = gyro->still_mean;
        gyro->calibrated = true;
        stir(gyro);
    }
}

/** Keeps the direction up fixed in the room while the device turns under it. */
static void carry_up(MoTechGyro *gyro, MoTechVec3 rate, float seconds) {
    const float speed = motech_vec3_length(rate);
    if (!(speed > 0.0f)) {
        return;
    }
    const float half = speed * seconds / 2.0f;
    const MoTechVec3 axis = motech_vec3_scale(rate, -sinf(half) / speed);
    const MoTechQuat back = motech_quat(axis.x, axis.y, axis.z, cosf(half));
    gyro->up = motech_vec3_normalize(motech_quat_rotate(back, gyro->up));
}

/** Takes gravity from the accelerometer, at once without a direction and slowly after that. */
static void take_accel(MoTechGyro *gyro, const MoTechSensorEvent *event) {
    const float span = widen(&gyro->still_accel, event->value, gyro->still_accels == 0);
    gyro->still_accels++;
    if (span > STILL_ACCEL_SPAN) {
        stir(gyro);
    }
    const uint64_t since = take_interval(&gyro->accel_ns, event->timestamp_ns);
    const float strength = motech_vec3_length(event->value);
    if (!isfinite(strength) || strength < FREE_FALL) {
        return;
    }
    const MoTechVec3 measured = motech_vec3_scale(event->value, 1.0f / strength);
    if (since == 0) {
        gyro->up = measured;
        return;
    }
    const float shake = fabsf(strength / GRAVITY - 1.0f) / SHAKE_PART;
    const float trust = fmaxf(0.0f, 1.0f - shake);
    const float part = trust * (float)((double)since * SECONDS_PER_NS) / SETTLE_SECONDS;
    const MoTechVec3 error = motech_vec3_sub(measured, gyro->up);
    gyro->up = motech_vec3_normalize(motech_vec3_add(gyro->up, motech_vec3_scale(error, part)));
}

/** The rate of the yaw in the space of the tune. */
static double yaw_rate(const MoTechGyro *gyro, MoTechGyroSpace space, MoTechVec3 rate) {
    bool known = motech_vec3_largest(gyro->up) > 0.0f;
    if (space == MOTECH_GYRO_SPACE_LOCAL || !known) {
        return (double)rate.y;
    }
    /* the pitch axis is left out, so a pitch of a leaning device never turns into a yaw */
    const double level = (double)rate.y * (double)gyro->up.y + (double)rate.z * (double)gyro->up.z;
    const double whole = hypot((double)rate.y, (double)rate.z);
    return copysign(fmin(fabs(level) * LEAN, whole), level);
}

/** Gives an angle the sign of its axis. */
static double flipped(bool invert, double angle) {
    return invert ? -angle : angle;
}

/** Takes one valid reading of the gyro and returns what it adds to the view. */
static MoTechLookAngles take_rate(MoTechGyro *gyro, const MoTechGyroTune *tune,
                                  const MoTechSensorEvent *event, bool active) {
    const uint64_t since = take_interval(&gyro->gyro_ns, event->timestamp_ns);
    if (since == 0) {
        stir(gyro);
    }
    const double seconds = (double)since * SECONDS_PER_NS;
    const MoTechVec3 rate = motech_vec3_sub(event->value, gyro->drift);
    watch_rate(gyro, event->value, event->timestamp_ns);
    carry_up(gyro, rate, (float)seconds);
    if (!active) {
        return (MoTechLookAngles){0};
    }
    const double scale = tune->sensitivity * seconds;
    const double yaw = yaw_rate(gyro, tune->space, rate) * scale;
    const double pitch = (double)rate.x * tune->vertical_ratio * scale;
    return (MoTechLookAngles){flipped(tune->invert_x, yaw), flipped(tune->invert_y, pitch)};
}

int motech_gyro_integrate(MoTechGyro *gyro, const MoTechGyroTune *tune,
                          const MoTechSensorEvent *event, MoTechGyroHold hold,
                          MoTechLookAngles *turned) {
    bool given = gyro && tune && event;
    if (!given || !turned) {
        return MOTECH_ERR_INVALID;
    }
    if (!tune_valid(tune) || !event_valid(event)) {
        return MOTECH_ERR_INVALID;
    }
    *turned = (MoTechLookAngles){0};
    if (event->type == MOTECH_INPUT_ACCEL) {
        take_accel(gyro, event);
        return MOTECH_OK;
    }
    *turned = take_rate(gyro, tune, event, motech_gyro_active(tune->mode, hold));
    return MOTECH_OK;
}
