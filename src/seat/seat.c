#include "motech/seat.h"

#include <float.h>
#include <math.h>

/* A dead zone percent maps to raw axis units on one line, where the factory percent is 8000 of
 * 32767. Every other percent lies on the same line. */
constexpr int DEAD_FACTORY_RAW = 8000;
constexpr float AXIS_FULL_RAW = 32767.0f;
constexpr float PERCENT_FULL = 100.0f;
constexpr int VERTICAL_RATIO_FACTORY_PERCENT = 100;
constexpr int HYSTERESIS_PERCENT = 10;
constexpr float DYNAMIC_KNEE = 0.6f;
constexpr float DYNAMIC_KNEE_VALUE = 0.36f;
constexpr float DYNAMIC_SLOPE = 1.6f;

MoTechSeatTuning motech_seat_defaults(void) {
    return (MoTechSeatTuning){
        .move_dead_zone = MOTECH_SEAT_FACTORY_DEAD_ZONE,
        .look_dead_zone = MOTECH_SEAT_FACTORY_DEAD_ZONE,
        .outer_dead_zone = 0,
        .shape = MOTECH_SEAT_SHAPE_RADIAL,
        .curve = MOTECH_SEAT_CURVE_LINEAR,
        .trigger_threshold = MOTECH_SEAT_FACTORY_TRIGGER,
        .move_sensitivity = MOTECH_SEAT_FACTORY_SENSITIVITY,
        .look_sensitivity = MOTECH_SEAT_FACTORY_SENSITIVITY,
        .look_vertical_ratio = VERTICAL_RATIO_FACTORY_PERCENT,
        .stick_invert_x = 0,
        .stick_invert_y = 0,
        .move_invert_x = 0,
        .move_invert_y = 0,
        .stick_layout = MOTECH_SEAT_STICKS_DEFAULT,
        .vibration = 1,
        .vibration_strength = MOTECH_SEAT_MAX_VIBRATION,
    };
}

/** Tells whether a value lies inside an inclusive range. */
static bool in_range(int v, int lo, int hi) {
    return v >= lo && v <= hi;
}

/** Tells whether the dead zone, sensitivity and ratio rows are inside their ranges. */
static bool scalars_valid(const MoTechSeatTuning *t) {
    bool dead_zones = in_range(t->move_dead_zone, 0, MOTECH_SEAT_MAX_DEAD_ZONE) &&
                      in_range(t->look_dead_zone, 0, MOTECH_SEAT_MAX_DEAD_ZONE) &&
                      in_range(t->outer_dead_zone, 0, MOTECH_SEAT_MAX_OUTER_DEAD_ZONE);
    bool responses =
        in_range(t->trigger_threshold, MOTECH_SEAT_MIN_TRIGGER, MOTECH_SEAT_MAX_TRIGGER) &&
        in_range(t->move_sensitivity, MOTECH_SEAT_MIN_SENSITIVITY, MOTECH_SEAT_MAX_SENSITIVITY) &&
        in_range(t->look_sensitivity, MOTECH_SEAT_MIN_SENSITIVITY, MOTECH_SEAT_MAX_SENSITIVITY);
    return dead_zones && responses &&
           in_range(t->look_vertical_ratio, MOTECH_SEAT_MIN_VERTICAL_RATIO,
                    MOTECH_SEAT_MAX_VERTICAL_RATIO);
}

/** Tells whether the enum, switch and strength rows hold defined values. */
static bool choices_valid(const MoTechSeatTuning *t) {
    bool sticks =
        in_range(t->shape, MOTECH_SEAT_SHAPE_RADIAL, MOTECH_SEAT_SHAPE_AXIAL) &&
        in_range(t->curve, MOTECH_SEAT_CURVE_LINEAR, MOTECH_SEAT_CURVE_DYNAMIC) &&
        in_range(t->stick_layout, MOTECH_SEAT_STICKS_DEFAULT, MOTECH_SEAT_STICKS_SOUTHPAW);
    bool stick_flips = in_range(t->stick_invert_x, 0, 1) && in_range(t->stick_invert_y, 0, 1);
    bool move_flips = in_range(t->move_invert_x, 0, 1) && in_range(t->move_invert_y, 0, 1);
    bool flips = stick_flips && move_flips;
    bool rumble = in_range(t->vibration, 0, 1) &&
                  in_range(t->vibration_strength, 0, MOTECH_SEAT_MAX_VIBRATION);
    return sticks && flips && rumble;
}

int motech_seat_validate(const MoTechSeatTuning *t) {
    if (!t || !scalars_valid(t) || !choices_valid(t)) {
        return MOTECH_ERR_INVALID;
    }
    return MOTECH_OK;
}

/** The response curve on a magnitude 0 to 1: precise is m^1.5, dynamic is m^2 then a line. */
static float curve_apply(float m, int curve) {
    if (m <= 0.0f) {
        return 0.0f;
    }
    if (m >= 1.0f) {
        return 1.0f;
    }
    if (curve == MOTECH_SEAT_CURVE_PRECISE) {
        return m * sqrtf(m);
    }
    if (curve == MOTECH_SEAT_CURVE_DYNAMIC) {
        return m <= DYNAMIC_KNEE ? m * m : DYNAMIC_KNEE_VALUE + (m - DYNAMIC_KNEE) * DYNAMIC_SLOPE;
    }
    return m;
}

/** One magnitude after both dead zones as 0 to 1, where anything above 1 minus outer is full. */
static float rescale(float m, float dead, float outer) {
    const float top = 1.0f - outer;
    if (m <= dead) {
        return 0.0f;
    }
    if (m >= top || top <= dead) {
        return 1.0f;
    }
    return (m - dead) / (top - dead);
}

/** The dead zone as a fraction of full travel, taken from its raw axis value. */
static float dead_fraction(int percent) {
    const int raw = percent * DEAD_FACTORY_RAW / MOTECH_SEAT_FACTORY_DEAD_ZONE;
    return (float)raw / AXIS_FULL_RAW;
}

/** Cuts a magnitude down to 1. */
static float clamp_unit(float v) {
    return v > 1.0f ? 1.0f : v;
}

/** The dead zones, shape and curve a stick passes through. */
typedef struct StickShape {
    float dead;
    float outer;
    int shape;
    int curve;
} StickShape;

/** An axis as a number: not a number reads as rest and an infinity as full travel. */
static float finite_axis(float v) {
    if (isnan(v)) {
        return 0.0f;
    }
    return isinf(v) ? copysignf(1.0f, v) : v;
}

/** A stick through its dead zones and curve, radial on the length or axial on each axis. */
static MoTechSeatVec stick(float x, float y, StickShape s) {
    x = finite_axis(x);
    y = finite_axis(y);
    if (s.shape == MOTECH_SEAT_SHAPE_AXIAL) {
        const float vx = curve_apply(rescale(clamp_unit(fabsf(x)), s.dead, s.outer), s.curve);
        const float vy = curve_apply(rescale(clamp_unit(fabsf(y)), s.dead, s.outer), s.curve);
        const float side_x = x < 0 ? -vx : vx;
        const float side_y = y < 0 ? -vy : vy;
        return (MoTechSeatVec){side_x, side_y};
    }
    /* A far out stick keeps its direction, and its squares cannot overflow. */
    const float largest = fmaxf(fabsf(x), fabsf(y));
    if (largest > 1.0f) {
        x /= largest;
        y /= largest;
    }
    const float length = sqrtf(x * x + y * y);
    if (length <= 0.0f) {
        return (MoTechSeatVec){0.0f, 0.0f};
    }
    const float m = curve_apply(rescale(clamp_unit(length), s.dead, s.outer), s.curve);
    return (MoTechSeatVec){x / length * m, y / length * m};
}

/** A move vector longer than the unit circle cut back to it, with its direction kept. */
static MoTechSeatVec cut_to_circle(MoTechSeatVec v) {
    const float length = sqrtf(v.x * v.x + v.y * v.y);
    if (length > 1.0f) {
        v.x /= length;
        v.y /= length;
    }
    return v;
}

/** A look component: not a number reads as rest and an overflow holds the largest float. */
static float held_component(float v) {
    if (isnan(v)) {
        return 0.0f;
    }
    return fminf(fmaxf(v, -FLT_MAX), FLT_MAX);
}

/** The outer dead zone of a tuning as a fraction of full travel. */
static float outer_fraction(const MoTechSeatTuning *t) {
    return (float)t->outer_dead_zone / PERCENT_FULL;
}

MoTechSeatVec motech_seat_move(const MoTechSeatTuning *t, float x, float y) {
    MoTechSeatVec v = stick(x, y,
                            (StickShape){dead_fraction(t->move_dead_zone), outer_fraction(t),
                                         t->shape, MOTECH_SEAT_CURVE_LINEAR});
    if (t->move_sensitivity > 0 && t->move_sensitivity != MOTECH_SEAT_FACTORY_SENSITIVITY) {
        const float gain = (float)t->move_sensitivity / (float)MOTECH_SEAT_FACTORY_SENSITIVITY;
        v.x *= gain;
        v.y *= gain;
    }
    /* At every sensitivity, so an axial corner is no faster at the factory one. */
    v = cut_to_circle(v);
    if (t->move_invert_x) {
        v.x = -v.x;
    }
    if (t->move_invert_y) {
        v.y = -v.y;
    }
    return v;
}

MoTechSeatVec motech_seat_look_shape(const MoTechSeatTuning *t, float x, float y) {
    return stick(
        x, y,
        (StickShape){dead_fraction(t->look_dead_zone), outer_fraction(t), t->shape, t->curve});
}

MoTechSeatVec motech_seat_look_scale(const MoTechSeatTuning *t, MoTechSeatVec v) {
    v.x = held_component(v.x);
    v.y = held_component(v.y * ((float)t->look_vertical_ratio / PERCENT_FULL));
    if (t->stick_invert_x) {
        v.x = -v.x;
    }
    if (t->stick_invert_y) {
        v.y = -v.y;
    }
    return v;
}

bool motech_seat_trigger_down(const MoTechSeatTuning *t, float travel, bool was_down) {
    const float press = (float)t->trigger_threshold / PERCENT_FULL;
    /* Subtracted in whole percent, so the release edge is the same float a caller gets for it. */
    const float release = (float)(t->trigger_threshold - HYSTERESIS_PERCENT) / PERCENT_FULL;
    if (was_down) {
        return travel > 0.0f && travel >= release;
    }
    return travel >= press;
}

float motech_seat_rumble(const MoTechSeatTuning *t) {
    return t->vibration ? (float)t->vibration_strength / PERCENT_FULL : 0.0f;
}

int motech_seat_semantic(MoTechSeatLayout layout, MoTechSeatFace face, MoTechSeatSemantic *out) {
    bool unknown_layout = layout != MOTECH_SEAT_SOUTH_CONFIRM && layout != MOTECH_SEAT_EAST_CONFIRM;
    if (!out || unknown_layout) {
        return MOTECH_ERR_INVALID;
    }
    const bool south_confirms = layout == MOTECH_SEAT_SOUTH_CONFIRM;
    if (face == MOTECH_SEAT_FACE_SOUTH) {
        *out = south_confirms ? MOTECH_SEAT_CONFIRM : MOTECH_SEAT_CANCEL;
    } else if (face == MOTECH_SEAT_FACE_EAST) {
        *out = south_confirms ? MOTECH_SEAT_CANCEL : MOTECH_SEAT_CONFIRM;
    } else if (face == MOTECH_SEAT_FACE_WEST) {
        *out = MOTECH_SEAT_ACTION;
    } else if (face == MOTECH_SEAT_FACE_NORTH) {
        *out = MOTECH_SEAT_OPTION;
    } else {
        return MOTECH_ERR_INVALID;
    }
    return MOTECH_OK;
}
