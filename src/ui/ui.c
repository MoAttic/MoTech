#include "motech/ui.h"

#include <float.h>
#include <math.h>

/* A 9 slice cuts each axis into three parts between four lines. */
constexpr int UI_SLICES_PER_AXIS = 3;
constexpr int UI_CUT_LINES = UI_SLICES_PER_AXIS + 1;
constexpr int UI_SLICE_COUNT = UI_SLICES_PER_AXIS * UI_SLICES_PER_AXIS;
constexpr float PERCENT_PER_WHOLE = 100.0f;
constexpr double SMOOTHSTEP_SLOPE_RATIO = 3.0;

/** A side or an inset: 0 for one that is not above 0, and never past the largest float. */
static float extent(float v) {
    return v > 0.0f ? (v < FLT_MAX ? v : FLT_MAX) : 0.0f;
}

/** An origin that is no finite number counts as 0. */
static float origin(float v) {
    return isfinite(v) ? v : 0.0f;
}

/** The point a length past a finite origin, never past the largest float. */
static float past(float from, float length) {
    return fminf(from + length, FLT_MAX);
}

/** Shrinks two opposite insets together until they fit the room. The sum is taken in double, so
 *  two large insets never add up to infinity. */
static void fit_insets(float *low, float *high, float room) {
    double sum = (double)*low + (double)*high;
    if (sum > (double)room) {
        double scale = (double)room / sum;
        *low = (float)((double)*low * scale);
        *high = (float)((double)*high * scale);
    }
}

void motech_ui_nine_slice(MoTechRect dst, MoTechInsets in, MoTechRect out[UI_SLICE_COUNT]) {
    float w = extent(dst.w);
    float h = extent(dst.h);
    float l = extent(in.left), r = extent(in.right);
    float t = extent(in.top), b = extent(in.bottom);
    fit_insets(&l, &r, w);
    fit_insets(&t, &b, h);
    float x = origin(dst.x);
    float y = origin(dst.y);
    float left_cut = past(x, l), far_x = past(x, w);
    float top_cut = past(y, t), far_y = past(y, h);
    /* rounding must not put the far cut before the near one */
    float xs[UI_CUT_LINES] = {x, left_cut, fmaxf(left_cut, far_x - r), far_x};
    float ys[UI_CUT_LINES] = {y, top_cut, fmaxf(top_cut, far_y - b), far_y};
    for (int row = 0; row < UI_SLICES_PER_AXIS; row++) {
        for (int col = 0; col < UI_SLICES_PER_AXIS; col++) {
            MoTechRect *o = &out[row * UI_SLICES_PER_AXIS + col];
            o->x = xs[col];
            o->y = ys[row];
            o->w = xs[col + 1] - xs[col];
            o->h = ys[row + 1] - ys[row];
        }
    }
}

MoTechRect motech_ui_safe_rect(float width, float height, float percent) {
    float w = extent(width);
    float h = extent(height);
    float limited = extent(percent);
    float p = (limited < MOTECH_UI_MAX_SAFE_PERCENT ? limited : MOTECH_UI_MAX_SAFE_PERCENT) /
              PERCENT_PER_WHOLE;
    MoTechRect r = {w * p, h * p, w * (1.0f - 2.0f * p), h * (1.0f - 2.0f * p)};
    return r;
}

void motech_ui_layout_compute(MoTechUiLayout *layout, float width, float height, float safe_percent,
                              float max_aspect) {
    MoTechRect screen = {0.0f, 0.0f, extent(width), extent(height)};
    layout->screen = screen;
    layout->safe = motech_ui_safe_rect(width, height, safe_percent);
    layout->center = layout->safe;
    if (max_aspect > 0.0f && layout->safe.h > 0.0f) {
        float limit = layout->safe.h * max_aspect;
        if (layout->safe.w > limit) {
            layout->center.x = layout->safe.x + (layout->safe.w - limit) * 0.5f;
            layout->center.w = limit;
        }
    }
}

MoTechRect motech_ui_anchor_rect(const MoTechUiLayout *layout, MoTechAnchor anchor, float w,
                                 float h, float off_x, float off_y) {
    const MoTechRect *s = &layout->safe;
    MoTechRect r = {0.0f, 0.0f, w, h};
    switch (anchor) {
    case MOTECH_ANCHOR_TOP_LEFT:
        r.x = s->x + off_x;
        r.y = s->y + off_y;
        break;
    case MOTECH_ANCHOR_TOP_RIGHT:
        r.x = s->x + s->w - w - off_x;
        r.y = s->y + off_y;
        break;
    case MOTECH_ANCHOR_BOTTOM_LEFT:
        r.x = s->x + off_x;
        r.y = s->y + s->h - h - off_y;
        break;
    case MOTECH_ANCHOR_BOTTOM_RIGHT:
        r.x = s->x + s->w - w - off_x;
        r.y = s->y + s->h - h - off_y;
        break;
    case MOTECH_ANCHOR_CENTER:
        r.x = layout->center.x + (layout->center.w - w) * 0.5f + off_x;
        r.y = layout->center.y + (layout->center.h - h) * 0.5f + off_y;
        break;
    }
    return r;
}

/** Narrows the next value. A part under half a float step would round away on every call and stall
 *  short of the target for ever, so it takes one float step instead. */
static float moved(float current, float target, double next) {
    float result = (float)next;
    return result == current && next != (double)current ? nextafterf(current, target) : result;
}

float motech_ui_approach(float current, float target, float rate, double dt) {
    if (!(dt > 0.0) || !(rate > 0.0f) || current == target || isnan(target)) {
        return current;
    }
    double step = (double)rate * dt;
    double dist = (double)target - (double)current;
    if (step >= fabs(dist)) {
        return target;
    }
    return moved(current, target, (double)current + (dist > 0.0 ? step : -step));
}

float motech_ui_smooth(float current, float target, float rate, double dt) {
    if (!(dt > 0.0) || !(rate > 0.0f) || current == target || isnan(target)) {
        return current;
    }
    double k = -expm1(-(double)rate * dt);
    if (k >= 1.0) {
        return target;
    }
    /* a part of an infinite way is no number */
    if (!(k > 0.0) || isinf(current)) {
        return current;
    }
    return moved(current, target, (double)current + ((double)target - (double)current) * k);
}

void motech_ui_transition_start(MoTechUiTransition *t, float from, float to, float duration) {
    t->from = from;
    t->to = to;
    t->duration = duration;
    t->elapsed = 0.0;
}

void motech_ui_transition_advance(MoTechUiTransition *t, double dt) {
    if (!(dt > 0.0) || motech_ui_transition_done(t)) {
        return;
    }
    double e = t->elapsed + dt;
    t->elapsed = e >= (double)t->duration ? (double)t->duration : e;
}

bool motech_ui_transition_done(const MoTechUiTransition *t) {
    return !(t->duration > 0.0f) || t->elapsed >= (double)t->duration;
}

float motech_ui_transition_value(const MoTechUiTransition *t) {
    if (motech_ui_transition_done(t)) {
        return t->to;
    }
    /* an infinite start leaves no way to take a part of, so it holds until the end */
    if (isinf(t->from)) {
        return t->from;
    }
    double x = t->elapsed / (double)t->duration;
    double eased = x * x * (SMOOTHSTEP_SLOPE_RATIO - 2.0 * x);
    /* no part yet, as at the start or with an endless duration, never takes 0 of an endless way */
    if (!(eased > 0.0)) {
        return t->from;
    }
    /* in double, since the way between two floats may not fit a float */
    return (float)((double)t->from + ((double)t->to - (double)t->from) * eased);
}
