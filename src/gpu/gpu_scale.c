#include <math.h>
#include <string.h>

#include "internal.h"

/**
 * @module The scaler of the software GPU device, which stretches a target over the output. A pixel
 * MUST NOT depend on which part of the output is drawn with it.
 */

/*
 * A bilinear sample mixes across and then down. All pixels of a column share their place across,
 * and most rows of a larger output read the same two rows of the target. So each row of the target
 * is mixed across once and kept, and an output row only mixes two kept rows down. The output is
 * drawn in strips of a fixed width, so the kept rows fit on the stack and every inner loop has a
 * constant length that a compiler turns into vector code.
 */

constexpr size_t COLUMNS = 128; /* of a strip */
constexpr size_t LINES = 2;     /* the kept rows, one for each parity */
constexpr size_t COLORS = 3;
constexpr uint32_t COLOR_BITS = 8;
constexpr uint32_t COLOR_MASK = 0xffu;
constexpr float COLOR_MOST = 255.0f;
constexpr uint32_t OPAQUE = 0xff000000u;

/** The columns of the target that a strip of the output reads. */
typedef struct Strip {
    int32_t left;
    int32_t count;
    int32_t from[COLUMNS]; /* the columns past count repeat the last one */
    int32_t to[COLUMNS];
    float across[COLUMNS]; /* the share of `to` */
} Strip;

/** One row of the target mixed across for a strip. */
typedef struct Line {
    int32_t row; /* below 0 for none */
    float color[COLORS][COLUMNS];
} Line;

/** Two neighbors of an axis and the share of the second. */
typedef struct Neighbors {
    int32_t from, to;
    float share;
} Neighbors;

/** One axis of the stretch: where it starts and how long it is on both sides. */
typedef struct Axis {
    int32_t dest, dest_size;
    int32_t source, source_size;
    bool linear;
} Axis;

/** Limits an index to the source range of an axis. */
static int32_t inside(const Axis *axis, int32_t i) {
    int32_t last = axis->source + axis->source_size - 1;
    if (i < axis->source) {
        return axis->source;
    }
    return i > last ? last : i;
}

/** The source pixels that the center of an output pixel lies between. */
static Neighbors neighbors_of(const Axis *axis, int32_t pixel) {
    float step = (float)((int64_t)pixel - axis->dest) + 0.5f;
    float at = (float)axis->source + step * (float)axis->source_size / (float)axis->dest_size;
    at += axis->linear ? -0.5f : MOTECH_GPU_TIE;
    float whole = floorf(at);
    if (!axis->linear) {
        int32_t only = inside(axis, (int32_t)whole);
        return (Neighbors){only, only, 0.0f};
    }
    int32_t first = (int32_t)whole;
    return (Neighbors){inside(axis, first), inside(axis, first + 1), at - whole};
}

/** Finds the columns of a strip. */
static void place_strip(Strip *strip, const Axis *axis, int32_t left, int32_t right) {
    strip->left = left;
    strip->count = right - left < (int32_t)COLUMNS ? right - left : (int32_t)COLUMNS;
    for (size_t i = 0; i < COLUMNS; i++) {
        int32_t column = (int32_t)i < strip->count ? (int32_t)i : strip->count - 1;
        Neighbors n = neighbors_of(axis, left + column);
        strip->from[i] = n.from;
        strip->to[i] = n.to;
        strip->across[i] = n.share;
    }
}

/** One color of a pixel from 0 to 1. */
static float color_of(uint32_t pixel, uint32_t shift) {
    return (float)(int32_t)((pixel >> shift) & COLOR_MASK) / COLOR_MOST;
}

/** Mixes one color of the pixels of a strip across. */
static void mix_color(float *out, const uint32_t *from, const uint32_t *to, const float *across,
                      uint32_t shift) {
    for (size_t i = 0; i < COLUMNS; i++) {
        float a = color_of(from[i], shift);
        out[i] = a + (color_of(to[i], shift) - a) * across[i];
    }
}

/** Mixes one row of a surface across. */
static void mix_across(Line *line, const Strip *strip, const uint32_t *pixels) {
    uint32_t from[COLUMNS];
    uint32_t to[COLUMNS];
    for (size_t i = 0; i < COLUMNS; i++) {
        from[i] = pixels[strip->from[i]];
        to[i] = pixels[strip->to[i]];
    }
    for (size_t c = 0; c < COLORS; c++) {
        mix_color(line->color[c], from, to, strip->across, (uint32_t)c * COLOR_BITS);
    }
}

/** Gives a row of the shown target mixed across. A woven show takes each parity from its target. */
static const Line *line_at(Line lines[LINES], const MoTechGpuFrame *f, const Strip *strip,
                           int32_t row) {
    bool odd = row % 2 != 0;
    Line *line = &lines[odd ? 1 : 0];
    if (line->row != row) {
        const MoTechGpuSurface *s = odd == (f->show->parity != 0) ? f->shown : f->other;
        int32_t stored = s->bottom_up ? s->height - 1 - row : row;
        mix_across(line, strip, s->color + (size_t)stored * (size_t)s->width);
        line->row = row;
    }
    return line;
}

/** Limits a color to 0 to 1 and rounds it to a byte. */
static uint32_t to_byte(float v) {
    float above = v > 0.0f ? v : 0.0f;
    float limited = above < 1.0f ? above : 1.0f;
    return (uint32_t)(int32_t)(limited * COLOR_MOST + 0.5f);
}

/** Mixes two rows down and writes the pixels of a strip. */
static void mix_down(const Line *top, const Line *low, float down, float brightness,
                     uint32_t *out) {
    for (size_t i = 0; i < COLUMNS; i++) {
        out[i] = OPAQUE;
    }
    for (size_t c = 0; c < COLORS; c++) {
        uint32_t shift = (uint32_t)c * COLOR_BITS;
        const float *from = top->color[c]; /* a pointer has no check that keeps GCC from vectors */
        const float *to = low->color[c];
        for (size_t i = 0; i < COLUMNS; i++) {
            float mixed = from[i] + (to[i] - from[i]) * down;
            out[i] |= to_byte(mixed * brightness) << shift;
        }
    }
}

void motech_gpu_scale(const MoTechGpuFrame *f, MoTechGpuRect part) {
    const MoTechGpuShow *show = f->show;
    const MoTechGpuReadback *capture = show->capture;
    const Axis across = {show->dest.x, show->dest.width, show->source.x, show->source.width,
                         show->linear != 0};
    const Axis down = {show->dest.y, show->dest.height, show->source.y, show->source.height,
                       show->linear != 0};
    size_t stride = (size_t)capture->rect.width;
    int32_t right = part.x + part.width;
    Strip strip = {.count = 0};
    for (int32_t left = part.x; left < right; left += strip.count) {
        Line lines[LINES] = {{.row = -1}, {.row = -1}};
        place_strip(&strip, &across, left, right);
        for (int32_t y = part.y; y < part.y + part.height; y++) {
            Neighbors rows = neighbors_of(&down, y);
            const Line *top = line_at(lines, f, &strip, rows.from);
            const Line *low = line_at(lines, f, &strip, rows.to);
            uint32_t out[COLUMNS];
            mix_down(top, low, rows.share, show->brightness, out);
            size_t at = (size_t)(y - capture->rect.y) * stride + (size_t)(left - capture->rect.x);
            memcpy(capture->pixels + at, out, (size_t)strip.count * sizeof out[0]);
        }
    }
}
