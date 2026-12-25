#include "motech/viewport.h"

#include <math.h>

constexpr float SLACK = 1e-5f;
constexpr float RATIO_PER_PERCENT = 0.01f;

/** Tells whether v is a finite value above zero. */
static bool positive(float v) {
    return isfinite(v) && v > 0.0f;
}

/** Tells whether both sides of a surface are finite and positive. */
static bool size_ok(float width, float height) {
    return positive(width) && positive(height);
}

/** Writes a derived length or ratio, refusing one that left the float range. */
static int store(float value, float *out) {
    if (!positive(value)) {
        return MOTECH_ERR_INVALID;
    }
    *out = value;
    return MOTECH_OK;
}

int motech_viewport_aspect(float width, float height, float *out) {
    if (!out || !size_ok(width, height)) {
        return MOTECH_ERR_INVALID;
    }
    return store(width / height, out);
}

int motech_viewport_orientation(float width, float height, MoTechViewportOrientation *out) {
    if (!out || !size_ok(width, height)) {
        return MOTECH_ERR_INVALID;
    }
    if (width > height) {
        *out = MOTECH_VIEWPORT_LANDSCAPE;
    } else if (width < height) {
        *out = MOTECH_VIEWPORT_PORTRAIT;
    } else {
        *out = MOTECH_VIEWPORT_SQUARE;
    }
    return MOTECH_OK;
}

int motech_viewport_width_for(float height, float aspect, float *out) {
    if (!out || !size_ok(height, aspect)) {
        return MOTECH_ERR_INVALID;
    }
    return store(height * aspect, out);
}

int motech_viewport_height_for(float width, float aspect, float *out) {
    if (!out || !size_ok(width, aspect)) {
        return MOTECH_ERR_INVALID;
    }
    return store(width / aspect, out);
}

int motech_viewport_unit(float width, float height, float *out) {
    if (!out || !size_ok(width, height)) {
        return MOTECH_ERR_INVALID;
    }
    *out = width < height ? width : height;
    return MOTECH_OK;
}

int motech_viewport_fit(float width, float height, float aspect, MoTechViewportRect *out) {
    if (!out || !size_ok(width, height) || !positive(aspect)) {
        return MOTECH_ERR_INVALID;
    }
    float w = width;
    float h = height;
    if (width / height > aspect) {
        w = height * aspect; /* surface is wider: pillarbox */
    } else {
        /* surface is taller or equal: letterbox. The quotient can round one step past height. */
        h = fminf(width / aspect, height);
    }
    if (!size_ok(w, h)) {
        return MOTECH_ERR_INVALID;
    }
    *out = (MoTechViewportRect){(width - w) * 0.5f, (height - h) * 0.5f, w, h};
    return MOTECH_OK;
}

/** Tells whether a rectangle is finite with no negative size. */
static bool rect_finite(float x, float y, float w, float h) {
    return isfinite(x) && isfinite(y) && isfinite(w) && isfinite(h) && w >= 0.0f && h >= 0.0f;
}

/** True when a span ends past the surface edge, summed in double so it cannot overflow. */
static bool past_edge(float origin, float length, float size) {
    return (double)origin + (double)length > (double)size * (1.0 + (double)SLACK);
}

int motech_viewport_resolve(float width, float height, MoTechNormRect norm,
                            MoTechViewportRect *out) {
    if (!out || !size_ok(width, height) || !rect_finite(norm.x, norm.y, norm.w, norm.h) ||
        norm.x < 0.0f || norm.y < 0.0f || norm.x + norm.w > 1.0f + SLACK ||
        norm.y + norm.h > 1.0f + SLACK) {
        return MOTECH_ERR_INVALID;
    }
    MoTechViewportRect r = {norm.x * width, norm.y * height, norm.w * width, norm.h * height};
    if (!rect_finite(r.x, r.y, r.w, r.h)) {
        return MOTECH_ERR_INVALID;
    }
    *out = r;
    return MOTECH_OK;
}

int motech_viewport_normalize(float width, float height, MoTechViewportRect rect,
                              MoTechNormRect *out) {
    if (!out || !size_ok(width, height) || !rect_finite(rect.x, rect.y, rect.w, rect.h) ||
        rect.x < 0.0f || rect.y < 0.0f || past_edge(rect.x, rect.w, width) ||
        past_edge(rect.y, rect.h, height)) {
        return MOTECH_ERR_INVALID;
    }
    *out = (MoTechNormRect){rect.x / width, rect.y / height, rect.w / width, rect.h / height};
    return MOTECH_OK;
}

int motech_viewport_safe_insets(float percent, MoTechNormInsets *out) {
    if (!out || !isfinite(percent) || percent < 0.0f ||
        percent > MOTECH_VIEWPORT_MAX_SAFE_PERCENT) {
        return MOTECH_ERR_INVALID;
    }
    float f = percent * RATIO_PER_PERCENT;
    *out = (MoTechNormInsets){f, f, f, f};
    return MOTECH_OK;
}

int motech_viewport_inset(float width, float height, MoTechNormInsets insets,
                          MoTechViewportRect *out) {
    if (!out || !size_ok(width, height) || !isfinite(insets.left) || !isfinite(insets.top) ||
        !isfinite(insets.right) || !isfinite(insets.bottom) || insets.left < 0.0f ||
        insets.top < 0.0f || insets.right < 0.0f || insets.bottom < 0.0f ||
        insets.left + insets.right >= 1.0f || insets.top + insets.bottom >= 1.0f) {
        return MOTECH_ERR_INVALID;
    }
    MoTechViewportRect r = {insets.left * width, insets.top * height,
                            (1.0f - insets.left - insets.right) * width,
                            (1.0f - insets.top - insets.bottom) * height};
    /* on a surface of the smallest floats the area left can round away */
    if (!size_ok(r.w, r.h)) {
        return MOTECH_ERR_INVALID;
    }
    *out = r;
    return MOTECH_OK;
}
