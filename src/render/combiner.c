#include "motech/combiner.h"

/* The sources of a cycle as sums that a shader can add up. */

/** The place of each channel in a color. */
enum : size_t { RED, GREEN, BLUE, OPACITY };

/** What a pixel brings to a sum, and NONE for a source that the draw brings. */
typedef enum Part : size_t {
    TEXEL,
    SHADE,
    LAST,
    TEXEL_ALPHA,
    SHADE_ALPHA,
    LAST_ALPHA,
    PARTS,
    NONE = PARTS
} Part;

/* The sums of a cycle, which are a - b, c and d, and where the parts of a cycle start. */
constexpr size_t FORMS = 3;
constexpr size_t LAST_ALPHA_ROW = 2 * FORMS;
constexpr size_t ALPHA_ROWS = LAST_ALPHA_ROW + 1;

/** One sum: a weight for each part of a pixel, and what the draw adds evenly. */
typedef struct Form {
    float weight[PARTS + 1]; /* the last one is of NONE, which no row takes */
    float even[MOTECH_VEC4_FLOATS];
} Form;

/** The part that a source is in a color, and in an alpha, where a color stands for its alpha. */
typedef struct SourceParts {
    Part color, alpha;
} SourceParts;
static const SourceParts SOURCE_PARTS[MOTECH_COMBINE_SOURCES] = {
    [MOTECH_COMBINE_LAST] = {LAST, LAST_ALPHA},
    [MOTECH_COMBINE_TEXEL] = {TEXEL, TEXEL_ALPHA},
    [MOTECH_COMBINE_PRIMARY] = {NONE, NONE},
    [MOTECH_COMBINE_SHADE] = {SHADE, SHADE_ALPHA},
    [MOTECH_COMBINE_ENVIRONMENT] = {NONE, NONE},
    [MOTECH_COMBINE_ONE] = {NONE, NONE},
    [MOTECH_COMBINE_ZERO] = {NONE, NONE},
    [MOTECH_COMBINE_TEXEL_ALPHA] = {TEXEL_ALPHA, TEXEL_ALPHA},
    [MOTECH_COMBINE_SHADE_ALPHA] = {SHADE_ALPHA, SHADE_ALPHA},
    [MOTECH_COMBINE_PRIMARY_ALPHA] = {NONE, NONE},
    [MOTECH_COMBINE_ENVIRONMENT_ALPHA] = {NONE, NONE},
    [MOTECH_COMBINE_LAST_ALPHA] = {LAST_ALPHA, LAST_ALPHA}};

/** The colors that the draw brings, by source. Every other source brings none. */
typedef struct Evens {
    float color[MOTECH_COMBINE_SOURCES][MOTECH_VEC4_FLOATS];
} Evens;

/** Fills the colors of the draw. An alpha that stands for a color is the same in every channel. */
static Evens evens_of(const float primary[MOTECH_VEC4_FLOATS],
                      const float environment[MOTECH_VEC4_FLOATS]) {
    Evens evens = {0};
    for (size_t i = RED; i < MOTECH_VEC4_FLOATS; i++) {
        evens.color[MOTECH_COMBINE_PRIMARY][i] = primary[i];
        evens.color[MOTECH_COMBINE_ENVIRONMENT][i] = environment[i];
        evens.color[MOTECH_COMBINE_ONE][i] = 1.0f;
        evens.color[MOTECH_COMBINE_PRIMARY_ALPHA][i] = primary[OPACITY];
        evens.color[MOTECH_COMBINE_ENVIRONMENT_ALPHA][i] = environment[OPACITY];
    }
    return evens;
}

/** True when every source of a cycle has a name. */
static bool cycle_valid(const MoTechCombineCycle *cycle) {
    uint32_t largest = 0;
    for (size_t i = 0; i < MOTECH_COMBINE_INPUTS; i++) {
        largest = cycle->color[i] > largest ? cycle->color[i] : largest;
        largest = cycle->alpha[i] > largest ? cycle->alpha[i] : largest;
    }
    return largest < MOTECH_COMBINE_SOURCES;
}

/** Adds a source to a sum, times a sign. */
static void add_source(Form *form, Part part, const float even[MOTECH_VEC4_FLOATS], float sign) {
    form->weight[part] += sign;
    for (size_t i = RED; i < MOTECH_VEC4_FLOATS; i++) {
        form->even[i] += sign * even[i];
    }
}

/** Writes one vec4. */
static void put_row(float row[MOTECH_VEC4_FLOATS], float x, float y, float z, float w) {
    row[RED] = x;
    row[GREEN] = y;
    row[BLUE] = z;
    row[OPACITY] = w;
}

int motech_combine_pack(const MoTechCombineCycle *cycle, const float primary[MOTECH_VEC4_FLOATS],
                        const float environment[MOTECH_VEC4_FLOATS], MoTechCombineForms *out) {
    if (!cycle || !primary || !environment) {
        return MOTECH_ERR_INVALID;
    }
    if (!out || !cycle_valid(cycle)) {
        return MOTECH_ERR_INVALID;
    }
    /* Which sum each input joins, and its sign there. */
    static constexpr size_t form_of[MOTECH_COMBINE_INPUTS] = {0, 0, 1, 2};
    static constexpr float sign_of[MOTECH_COMBINE_INPUTS] = {1.0f, -1.0f, 1.0f, 1.0f};
    const Evens evens = evens_of(primary, environment);
    Form color[FORMS] = {0}, alpha[FORMS] = {0};
    for (size_t i = 0; i < MOTECH_COMBINE_INPUTS; i++) {
        const MoTechCombineSource c = cycle->color[i];
        const MoTechCombineSource a = cycle->alpha[i];
        add_source(&color[form_of[i]], SOURCE_PARTS[c].color, evens.color[c], sign_of[i]);
        add_source(&alpha[form_of[i]], SOURCE_PARTS[a].alpha, evens.color[a], sign_of[i]);
    }
    *out = (MoTechCombineForms){0};
    for (size_t i = 0; i < FORMS; i++) {
        const float *c = color[i].weight;
        const float *even = color[i].even;
        const float *a = alpha[i].weight;
        put_row(out->rows[2 * i], c[TEXEL], c[SHADE], c[LAST], c[TEXEL_ALPHA]);
        put_row(out->rows[2 * i + 1], even[RED], even[GREEN], even[BLUE], c[SHADE_ALPHA]);
        out->rows[LAST_ALPHA_ROW][i] = c[LAST_ALPHA];
        put_row(out->rows[ALPHA_ROWS + i], a[TEXEL_ALPHA], a[SHADE_ALPHA], a[LAST_ALPHA],
                alpha[i].even[OPACITY]);
    }
    return MOTECH_OK;
}
