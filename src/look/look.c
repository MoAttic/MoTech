#include "motech/look.h"

#include <float.h>
#include <math.h>

/**
 * True for a double that is neither infinite nor a NaN.
 * The isfinite macro of MinGW-w64 also names a float branch for a double, which narrows it.
 */
static bool finite_double(double value) {
    return fabs(value) <= DBL_MAX;
}

/**
 * Holds an alpha inside 0 to 1.
 * @behavior Returns 1 for an alpha that is not finite or above 1 and 0 for one below 0.
 * @invariant Pure: the result is always inside 0 to 1.
 */
static double clamp_alpha(double alpha) {
    if (!finite_double(alpha) || alpha > 1.0) {
        return 1.0;
    }
    return alpha < 0.0 ? 0.0 : alpha;
}

/**
 * Holds a sum of angles inside the range of a double.
 * @behavior Returns the largest double of the same sign for an infinite sum.
 * @invariant Pure: sum_fits adds in one order, and another order can round past that range.
 */
static double held(double angle) {
    return fmax(-DBL_MAX, fmin(angle, DBL_MAX));
}

/**
 * True when the sizes of three angles of the latch add up to a finite double.
 * @behavior Adds their sizes, so the signs of the later sums do not matter.
 * @invariant Pure: a NaN or an infinite angle gives false.
 */
static bool sum_fits(double carry, double shown, double pending) {
    return finite_double(fabs(carry) + fabs(shown) + fabs(pending));
}

int motech_look_add(MoTechLook *look, const MoTechLookTune *tune, double dx, double dy) {
    if (!look || !tune) {
        return MOTECH_ERR_INVALID;
    }
    bool tuned = finite_double(tune->yaw_per_count) && finite_double(tune->pitch_per_count);
    bool moved = finite_double(dx) && finite_double(dy);
    if (!tuned || !moved) {
        return MOTECH_ERR_INVALID;
    }
    const double yaw = dx * tune->yaw_per_count;
    const double pitch = dy * tune->pitch_per_count * (tune->invert_pitch ? -1.0 : 1.0);
    const MoTechLookOffset next = {look->pending.yaw + yaw, look->pending.pitch + pitch};
    if (!sum_fits(look->carry.yaw, look->shown.yaw, next.yaw) ||
        !sum_fits(look->carry.pitch, look->shown.pitch, next.pitch)) {
        return MOTECH_ERR_INVALID;
    }
    look->pending = next;
    return MOTECH_OK;
}

bool motech_look_take(MoTechLook *look, MoTechLookOffset *out) {
    if (!look || !out) {
        if (out) {
            *out = (MoTechLookOffset){0};
        }
        return false;
    }
    *out = look->pending;
    look->shown.yaw = held(look->shown.yaw + look->pending.yaw);
    look->shown.pitch = held(look->shown.pitch + look->pending.pitch);
    look->pending = (MoTechLookOffset){0};
    return out->yaw != 0.0 || out->pitch != 0.0;
}

int motech_look_picture(MoTechLook *look, double alpha, MoTechLookOffset *out) {
    if (!look || !out) {
        return MOTECH_ERR_INVALID;
    }
    alpha = clamp_alpha(alpha);
    MoTechLookOffset moved;
    (void)motech_look_take(look, &moved);
    look->last_alpha = alpha;
    *out = (MoTechLookOffset){held(look->shown.yaw + look->carry.yaw * (1.0 - alpha)),
                              held(look->shown.pitch + look->carry.pitch * (1.0 - alpha))};
    return MOTECH_OK;
}

void motech_look_tick(MoTechLook *look) {
    if (!look) {
        return;
    }
    const double keep = 1.0 - look->last_alpha;
    const MoTechLookOffset last = {held(look->shown.yaw + look->carry.yaw * keep),
                                   held(look->shown.pitch + look->carry.pitch * keep)};
    /* at alpha 1 nothing is left of this carry, so a second tick without a picture drops it */
    *look = (MoTechLook){.carry = last, .last_alpha = 1.0};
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
