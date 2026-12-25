#include "motech/font.h"

#include <math.h>

#include "font_data.h"

constexpr float ASCENT_UNITS = 795.0f;
constexpr float DESCENT_UNITS = 205.0f;

static bool size_ok(float size) {
    return isfinite(size) && size > 0.0f;
}

static bool supported(uint32_t cp) {
    return cp >= MOTECH_FONT_FIRST && cp <= MOTECH_FONT_LAST;
}

static float em_scale(float size) {
    return size / (float)MOTECH_FONT_UNITS_PER_EM;
}

static float kern_units(uint32_t left, uint32_t right) {
    uint32_t key =
        (left - MOTECH_FONT_FIRST) * MOTECH_FONT_GLYPH_COUNT + (right - MOTECH_FONT_FIRST);
    size_t lo = 0;
    size_t hi = MOTECH_FONT_KERN_COUNT;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        uint32_t k = motech_font_kern_data[mid].key;
        if (k == key) {
            return (float)motech_font_kern_data[mid].value;
        }
        if (k < key) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return 0.0f;
}

const uint8_t *motech_font_atlas(void) {
    return motech_font_atlas_data;
}

int motech_font_glyph(uint32_t codepoint, MoTechFontGlyph *out) {
    if (out == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    if (!supported(codepoint)) {
        return MOTECH_ERR_NOT_FOUND;
    }
    *out = motech_font_glyph_data[codepoint - MOTECH_FONT_FIRST];
    return MOTECH_OK;
}

int motech_font_kerning(uint32_t left, uint32_t right, float size, float *out) {
    if (out == nullptr || !size_ok(size)) {
        return MOTECH_ERR_INVALID;
    }
    if (!supported(left) || !supported(right)) {
        return MOTECH_ERR_NOT_FOUND;
    }
    *out = kern_units(left, right) * em_scale(size);
    return MOTECH_OK;
}

float motech_font_ascent(float size) {
    return size_ok(size) ? ASCENT_UNITS * em_scale(size) : 0.0f;
}

float motech_font_descent(float size) {
    return size_ok(size) ? DESCENT_UNITS * em_scale(size) : 0.0f;
}

float motech_font_line_height(float size) {
    return motech_font_ascent(size) + motech_font_descent(size);
}

float motech_font_sdf_range(float size) {
    /* in double, since the spread times a large size does not fit a float */
    double range = (double)MOTECH_FONT_SDF_SPREAD * (double)size / (double)MOTECH_FONT_BAKE_PX;
    return size_ok(size) ? (float)range : 0.0f;
}

/* Walks the string once. Counts the quads and the pen advance, and writes the quads when out is
 * set. Clears placed when a corner leaves the float range. */
static int walk(const char *text, float size, float x, float y, MoTechFontQuad *out, size_t cap,
                size_t *quads, float *end_x, bool *placed) {
    float em = em_scale(size);
    float px = size / (float)MOTECH_FONT_BAKE_PX;
    float pen = x;
    size_t n = 0;
    uint32_t prev = 0;
    for (const unsigned char *p = (const unsigned char *)text; *p != 0; p++) {
        uint32_t cp = *p;
        if (!supported(cp)) {
            return MOTECH_ERR_NOT_FOUND;
        }
        if (prev != 0) {
            pen += kern_units(prev, cp) * em;
        }
        const MoTechFontGlyph *g = &motech_font_glyph_data[cp - MOTECH_FONT_FIRST];
        if (g->w != 0 && g->h != 0) {
            float x0 = pen + (float)g->xoff * px;
            float y0 = y + (float)g->yoff * px;
            float x1 = x0 + (float)g->w * px;
            float y1 = y0 + (float)g->h * px;
            *placed = *placed && isfinite(x0) && isfinite(y0) && isfinite(x1) && isfinite(y1);
            if (out != nullptr && n < cap) {
                out[n] = (MoTechFontQuad){
                    x0,
                    y0,
                    x1,
                    y1,
                    (float)g->x / (float)MOTECH_FONT_ATLAS_W,
                    (float)g->y / (float)MOTECH_FONT_ATLAS_H,
                    (float)(g->x + g->w) / (float)MOTECH_FONT_ATLAS_W,
                    (float)(g->y + g->h) / (float)MOTECH_FONT_ATLAS_H,
                };
            }
            n++;
        }
        pen += (float)g->advance * em;
        prev = cp;
    }
    *quads = n;
    *end_x = pen;
    return MOTECH_OK;
}

int motech_font_measure(const char *text, float size, float *width) {
    if (text == nullptr || width == nullptr || !size_ok(size)) {
        return MOTECH_ERR_INVALID;
    }
    size_t quads = 0;
    float end = 0.0f;
    bool placed = true; /* a measure reads the pen only */
    int rc = walk(text, size, 0.0f, 0.0f, nullptr, 0, &quads, &end, &placed);
    if (rc != MOTECH_OK) {
        return rc;
    }
    if (!isfinite(end)) {
        return MOTECH_ERR_INVALID;
    }
    *width = end;
    return MOTECH_OK;
}

int motech_font_layout(const char *text, float size, float x, float baseline_y, MoTechFontQuad *out,
                       size_t cap, size_t *count) {
    if (text == nullptr || count == nullptr || !size_ok(size) || (out == nullptr && cap != 0) ||
        !isfinite(x) || !isfinite(baseline_y)) {
        return MOTECH_ERR_INVALID;
    }
    size_t quads = 0;
    float end = 0.0f;
    bool placed = true;
    int rc = walk(text, size, x, baseline_y, nullptr, 0, &quads, &end, &placed);
    if (rc != MOTECH_OK) {
        return rc;
    }
    if (!placed || !isfinite(end)) {
        return MOTECH_ERR_INVALID;
    }
    *count = quads;
    if (quads > cap) {
        return MOTECH_ERR_FULL;
    }
    return walk(text, size, x, baseline_y, out, cap, &quads, &end, &placed);
}
