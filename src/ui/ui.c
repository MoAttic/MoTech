#include "motech/ui.h"

#include <math.h>

static float clampf(float v, float lo, float hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

static float nonneg(float v) {
    return v > 0.0f ? v : 0.0f;
}

void motech_ui_nine_slice(MoTechRect dst, MoTechInsets in, MoTechRect out[9]) {
    float w = nonneg(dst.w);
    float h = nonneg(dst.h);
    float l = nonneg(in.left), r = nonneg(in.right);
    float t = nonneg(in.top), b = nonneg(in.bottom);
    if (l + r > w && l + r > 0.0f) {
        float s = w / (l + r);
        l *= s;
        r *= s;
    }
    if (t + b > h && t + b > 0.0f) {
        float s = h / (t + b);
        t *= s;
        b *= s;
    }
    float xs[4] = {dst.x, dst.x + l, dst.x + w - r, dst.x + w};
    float ys[4] = {dst.y, dst.y + t, dst.y + h - b, dst.y + h};
    for (int row = 0; row < 3; row++) {
        for (int col = 0; col < 3; col++) {
            MoTechRect *o = &out[row * 3 + col];
            o->x = xs[col];
            o->y = ys[row];
            o->w = xs[col + 1] - xs[col];
            o->h = ys[row + 1] - ys[row];
        }
    }
}

MoTechRect motech_ui_safe_rect(float width, float height, float percent) {
    float p = clampf(percent, 0.0f, MOTECH_UI_MAX_SAFE_PERCENT) / 100.0f;
    MoTechRect r = {width * p, height * p, width * (1.0f - 2.0f * p), height * (1.0f - 2.0f * p)};
    return r;
}

void motech_ui_layout_compute(MoTechUiLayout *layout, float width, float height, float safe_percent,
                              float max_aspect) {
    MoTechRect screen = {0.0f, 0.0f, width, height};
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

float motech_ui_approach(float current, float target, float rate, double dt) {
    if (!(dt > 0.0) || !(rate > 0.0f) || current == target) {
        return current;
    }
    double step = (double)rate * dt;
    double dist = (double)target - (double)current;
    if (step >= fabs(dist)) {
        return target;
    }
    return (float)((double)current + (dist > 0.0 ? step : -step));
}

float motech_ui_smooth(float current, float target, float rate, double dt) {
    if (!(dt > 0.0) || !(rate > 0.0f)) {
        return current;
    }
    double k = 1.0 - exp(-(double)rate * dt);
    return (float)((double)current + ((double)target - (double)current) * k);
}

void motech_ui_transition_start(MoTechUiTransition *t, float from, float to, float duration) {
    t->from = from;
    t->to = to;
    t->duration = duration;
    t->elapsed = 0.0f;
}

void motech_ui_transition_advance(MoTechUiTransition *t, double dt) {
    if (!(dt > 0.0) || motech_ui_transition_done(t)) {
        return;
    }
    double e = (double)t->elapsed + dt;
    t->elapsed = e >= (double)t->duration ? t->duration : (float)e;
}

bool motech_ui_transition_done(const MoTechUiTransition *t) {
    return !(t->duration > 0.0f) || t->elapsed >= t->duration;
}

float motech_ui_transition_value(const MoTechUiTransition *t) {
    if (motech_ui_transition_done(t)) {
        return t->to;
    }
    float x = t->elapsed / t->duration;
    float eased = x * x * (3.0f - 2.0f * x);
    return t->from + (t->to - t->from) * eased;
}
