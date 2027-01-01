#include "motech/font.h"

#include <float.h>
#include <math.h>

#include "font_data.h"

constexpr float ASCENT_UNITS = 795.0f;
constexpr float DESCENT_UNITS = 205.0f;

/**
 * Tells whether a font size is a normal float above 0. A subnormal one rounds metrics to 0.
 * The isnormal macro of 32 bit MinGW-w64 classifies in the wider x87 format, so it passes one.
 */
static bool size_ok(float size) {
    return size >= FLT_MIN && size <= FLT_MAX;
}

/** Tells whether the baked font has a glyph for a codepoint. */
static bool supported(uint32_t cp) {
    return cp >= MOTECH_FONT_FIRST && cp <= MOTECH_FONT_LAST;
}

/** Gives the pixels per font unit at a size. */
static float em_scale(float size) {
    return size / (float)MOTECH_FONT_UNITS_PER_EM;
}

/** Looks up the kerning of a supported pair in font units, or 0 when it has none. */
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

/** One pass over a string: where it starts, where the quads go and what it found. */
typedef struct Line {
    float size;
    float x;
    float y;
    MoTechFontQuad *out; /* may be nullptr to count only */
    size_t cap;
    size_t quads;
    float end_x;
    bool placed; /* cleared when a corner leaves the float range */
} Line;

/** Places the quad of a glyph with ink at the pen and counts it. */
static void add_quad(Line *line, const MoTechFontGlyph *g, float pen) {
    float px = line->size / (float)MOTECH_FONT_BAKE_PX;
    float x0 = pen + (float)g->xoff * px;
    float y0 = line->y + (float)g->yoff * px;
    float x1 = x0 + (float)g->w * px;
    float y1 = y0 + (float)g->h * px;
    bool near_finite = isfinite(x0) && isfinite(y0);
    bool far_finite = isfinite(x1) && isfinite(y1);
    line->placed = line->placed && near_finite && far_finite;
    if (line->out != nullptr && line->quads < line->cap) {
        line->out[line->quads] = (MoTechFontQuad){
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
    line->quads++;
}

/** Walks the string once. Counts the quads and the pen advance, and writes the quads when out is
 *  set. */
static int walk(const char *text, Line *line) {
    float em = em_scale(line->size);
    float pen = line->x;
    uint32_t prev = 0;
    line->quads = 0;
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
            add_quad(line, g, pen);
        }
        pen += (float)g->advance * em;
        prev = cp;
    }
    line->end_x = pen;
    return MOTECH_OK;
}

int motech_font_measure(const char *text, float size, float *width) {
    if (text == nullptr || width == nullptr || !size_ok(size)) {
        return MOTECH_ERR_INVALID;
    }
    Line line = {.size = size, .placed = true}; /* a measure reads the pen only */
    int rc = walk(text, &line);
    if (rc != MOTECH_OK) {
        return rc;
    }
    if (!isfinite(line.end_x)) {
        return MOTECH_ERR_INVALID;
    }
    *width = line.end_x;
    return MOTECH_OK;
}

int motech_font_layout(const char *text, MoTechFontPen pen, MoTechFontQuad *out, size_t cap,
                       size_t *count) {
    bool unset = text == nullptr || count == nullptr || !size_ok(pen.size);
    bool no_room = out == nullptr && cap != 0;
    bool finite = isfinite(pen.x) && isfinite(pen.baseline_y);
    if (unset || no_room || !finite) {
        return MOTECH_ERR_INVALID;
    }
    Line line = {.size = pen.size, .x = pen.x, .y = pen.baseline_y, .placed = true};
    int rc = walk(text, &line);
    if (rc != MOTECH_OK) {
        return rc;
    }
    if (!line.placed || !isfinite(line.end_x)) {
        return MOTECH_ERR_INVALID;
    }
    *count = line.quads;
    if (line.quads > cap) {
        return MOTECH_ERR_FULL;
    }
    line.out = out;
    line.cap = cap;
    return walk(text, &line);
}

int motech_font_check(MoTechFontPen pen, MoTechFontQuad *out) {
    bool finite = isfinite(pen.x) && isfinite(pen.baseline_y);
    if (out == nullptr || !size_ok(pen.size) || !finite) {
        return MOTECH_ERR_INVALID;
    }
    MoTechFontQuad quad = {0};
    Line line = {.size = pen.size, .y = pen.baseline_y, .out = &quad, .cap = 1, .placed = true};
    add_quad(&line, &motech_font_check_data, pen.x);
    if (!line.placed) {
        return MOTECH_ERR_INVALID;
    }
    *out = quad;
    return MOTECH_OK;
}
